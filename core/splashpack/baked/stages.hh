#pragma once

// The stages of exportSplashpackBaked (splashpack/baked.cpp), in the order it
// runs them, and the state they share.

#include <functional>

#include "compactmesh.hh"
#include "splashpack/internal.hh"

namespace splash {

namespace splashpack_detail {

namespace baked_export {

struct SkinOut {
    size_t exporter;
    std::vector<BakedClip> clips;
    size_t boneCount;
    std::vector<std::array<int16_t, 3>> bind;
    std::vector<std::string> names;
};

struct BgSprite {
    int x, y, w, h;
    int nearSZ;  // 0 for the image
    int sheet;   // index into sheets, -1 for the image's own texture
    int u, v;    // inside the sheet
    PsxTexture* tex;
};
struct BgOut {
    const FlatObject* flat;
    BgEngineCamera cam;
    bool showAtStart = false;
    std::vector<BgSprite> image, layers;
    std::vector<PsxTexture*> sheets;
};

struct ShadowOut {
    uint16_t object;
    uint8_t mode;
    uint8_t darkness;
    uint16_t size;
    uint32_t bumpBytes;
};

// A spawn pool: a run of copies of one object in the game object table.
struct PoolOut {
    uint16_t first, count;
    std::string name;
};

struct BakedExport {
    BakedExport(const Scene& s, const fs::path& r, const fs::path& o, const ExportOptions& po, const GeneratedLua* g)
        : scene(s), root(r), out(o), projectOptions(po), gen(g) {}

    // The export's arguments.
    const Scene& scene;
    const fs::path& root;
    const fs::path& out;
    const ExportOptions& projectOptions;
    const GeneratedLua* gen;

    ExportOptions options;
    ExportResult res;
    float gte = 0;
    std::vector<FlatObject> flat;

    std::map<std::string, std::unique_ptr<Mesh>> meshes;
    std::deque<Mesh> terrainMeshes;                          // built from terrain grids, one per terrain object
    std::map<const Object*, TerrainComponent> terrainGrids;  // the grids they were built from
    bool hasHeightmaps = false;
    std::map<std::string, Image> images;
    std::deque<PsxTexture> textureStore;
    std::function<const Mesh*(const std::string&)> meshFor;
    std::function<const Image&(const std::string&)> imageFor;
    std::vector<uint8_t> memCard;
    std::vector<SceneLight> lights, bakedOnlyLights;
    std::vector<RuntimeLight> runtimeLights;
    std::vector<ExpObject> exporters;
    std::vector<SkinOut> skins;

    std::vector<UICanvas> canvases;
    std::vector<std::vector<PsxTexture*>> uiTextures;
    std::vector<std::vector<int>> uiSheets;
    std::vector<FontSheet> fontSheets;
    std::vector<std::array<int, 2>> fontVram;
    std::map<std::string, int> fontIndex;  // name -> 1-based index (0 = system font)
    std::vector<bool> blendedSheet;
    std::vector<PsxTexture*> spriteTextures;
    std::vector<BgOut> backgrounds;
    ScriptNames scriptNamed;
    VramLayout vram;

    std::vector<std::string> luaFiles;
    std::vector<const FlatObject*> triggers;
    std::vector<const FlatObject*> interactables, audioSources, agents;
    std::vector<std::vector<uint8_t>> audioData;
    std::vector<std::string> luaData, luaSources;
    const FlatObject* playerObj = nullptr;
    const FlatObject* navObj = nullptr;
    Vec3 navSpawn{};
    Vec3 playerPos{};
    Quat playerRot{};
    float playerHeight = 1.8f, playerRadius = 0.5f, moveSpeed = 3.f, sprintSpeed = 8.f, jumpHeight = 2.f,
          gravity = 20.f, turnSpeed = 105.46875f, stickThreshold = 0.5f;
    bool sprintToggle = false;
    std::vector<bool> streamed;
    std::vector<StreamRegionOut> streamRegions;
    Bvh bvh;
    RoomObjects roomObjs;
    RoomSet rooms;
    std::function<int16_t(const std::string&)> luaIndex;
    int clutCount = 0;
    int colliderCount = 0;
    NavMesh nav;
    Mover mover;                  // who it was built for
    std::vector<Vec3> navStarts;  // where the player and the agents start
    std::vector<ShadowOut> shadows;
    bool hasShadows = false;
    std::vector<size_t> shiny;
    bool hasShine = false;
    std::vector<PoolOut> pools;
    std::vector<particles::Record> emitters;
    bool hasParticles = false;

    BinWriter w;
    bool hasLights = false;
    size_t nameTableOffsetPos = 0;
    size_t audioTableOffsetPos = 0;
    size_t cutsceneTableOffsetPos = 0;
    size_t uiTableOffsetPos = 0;
    size_t animationTableOffsetPos = 0;
    size_t skinTableOffsetPos = 0;
    size_t memcardTableOffsetPos = 0;
    size_t streamTableOffsetPos = 0;
    size_t spriteTableOffsetPos = 0;
    size_t spriteAnimCount = 0;
    size_t tilemapTableOffsetPos = 0;
    size_t lightTableOffsetPos = 0;
    size_t shadowTableOffsetPos = 0;
    size_t backgroundTableOffsetPos = 0;
    size_t shineTableOffsetPos = 0;
    size_t particleTableOffsetPos = 0;
    size_t spawnPoolTableOffsetPos = 0;
    size_t terrainTableOffsetPos = 0;
    size_t lodTableOffsetPos = 0;
    bool hasLods = false;
    size_t startSoundTableOffsetPos = 0;
    // Of audioSources, the clips that play on start and that the engine can: ones with data.
    std::vector<size_t> startSounds;
    // Platforms that move and their regions in `nav`, which belong to nothing else.
    struct MovingPlatform {
        const Object* object;
        size_t firstRegion, regionCount;
        // What stops the player from walking into it, where it starts: its box up
        // to a step below the top. None for one that is no higher than a step.
        Bounds sides;
        bool hasSides = false;
    };
    std::vector<MovingPlatform> movingPlatforms;
    // The game object index of an exported object, 0xFFFF for none.
    uint16_t exporterOf(const Object* o) const {
        for (size_t i = 0; i < exporters.size(); i++)
            if (exporters[i].obj == o) return uint16_t(i);
        return 0xFFFF;
    }
    size_t movingPlatformTableOffsetPos = 0;
    std::vector<size_t> luaOffsetPos;
    std::vector<size_t> meshOffsetPos;
    std::function<void(BinWriter&, const ExpObject&, const PsxTri&)> writeTri;
    std::vector<std::vector<uint8_t>> meshData;  // each object's mesh data as the pack holds it, by index
    std::vector<char> compact;                   // ... which of them are compact meshes (compactmesh.hh)
    fs::path outPath;
};

// Lights, objects, textures, skins and triangles (baked/objects.cpp).
std::optional<ExportResult> beginExport(BakedExport& bk);
void setupLoaders(BakedExport& bk);
void buildMemCard(BakedExport& bk);
void collectLights(BakedExport& bk);
std::optional<ExportResult> collectExporters(BakedExport& bk);
std::optional<ExportResult> copySpawnPools(BakedExport& bk);
void orderExporters(BakedExport& bk);
std::optional<ExportResult> listSpawnPools(BakedExport& bk);
std::optional<ExportResult> bakeSkins(BakedExport& bk);
std::optional<ExportResult> buildTriangles(BakedExport& bk);

// UI, sprite sheets, baked backgrounds and VRAM packing (baked/textures.cpp).
void prepareCanvases(BakedExport& bk);
std::optional<ExportResult> convertSpriteSheets(BakedExport& bk);
void bakeBackgrounds(BakedExport& bk);
void packTextures(BakedExport& bk);
void checkBackgroundVram(BakedExport& bk);
void checkSpriteSheetPages(BakedExport& bk);
std::optional<ExportResult> buildVramMap(BakedExport& bk);
void remapTextures(BakedExport& bk);

// Lua, audio, the player, streaming, the BVH and rooms (baked/world.cpp).
std::optional<ExportResult> loadScriptsAndAudio(BakedExport& bk);
std::optional<ExportResult> findPlayer(BakedExport& bk);
void sizeOrderingTable(BakedExport& bk);
void planWorldStreaming(BakedExport& bk);
void buildSceneBvh(BakedExport& bk);
std::optional<ExportResult> buildRoomsAndReverb(BakedExport& bk);
void prepareTableCounts(BakedExport& bk);

// Navigation, shadows, shine, particles and render buffer sizes (baked/features.cpp).
// The mesh, wanted by the baked backgrounds, then its rooms and what the stats say of it.
std::optional<ExportResult> buildNavMesh(BakedExport& bk);
std::optional<ExportResult> buildNavigation(BakedExport& bk);
void collectShadows(BakedExport& bk);
void collectShine(BakedExport& bk);
std::optional<ExportResult> collectParticles(BakedExport& bk);
void sizeBumpAllocator(BakedExport& bk);

// What the console draws in the wrong order (baked/sorting.cpp).
void checkSorting(BakedExport& bk);

// The header and the tables before the mesh data (baked/header.cpp).
void writeHeader(BakedExport& bk);
void writeLuaMetadata(BakedExport& bk);
void writeGameObjects(BakedExport& bk);
void writeColliders(BakedExport& bk);
void writeTriggerBoxes(BakedExport& bk);
void writeBvh(BakedExport& bk);
void writeInteractables(BakedExport& bk);
void writeAgents(BakedExport& bk);
void writeNavAndRooms(BakedExport& bk);
void writeAtlasAndClutTables(BakedExport& bk);
void writeLuaData(BakedExport& bk);

// Mesh data and the tables after it (baked/tables.cpp).
void packMeshes(BakedExport& bk);
void writeMeshData(BakedExport& bk);
void writeObjectNames(BakedExport& bk);
void writeAudioTable(BakedExport& bk);
std::optional<ExportResult> writeSequenceTables(BakedExport& bk);
void writeSkins(BakedExport& bk);
void writeUiAndSprites(BakedExport& bk);
void writeTilemapTable(BakedExport& bk);
void writeLights(BakedExport& bk);
void writeShadows(BakedExport& bk);
void writeBackgrounds(BakedExport& bk);
void writeShine(BakedExport& bk);
void writeParticleTable(BakedExport& bk);
void writeLodTable(BakedExport& bk);
void writeStartSounds(BakedExport& bk);
void writeMovingPlatforms(BakedExport& bk);
void writeMemCardRecord(BakedExport& bk);
void writeStreamTable(BakedExport& bk);
void writeSpawnPools(BakedExport& bk);
void writeTerrains(BakedExport& bk);

// The .geo, .vram and .spu files and the memory stats (baked/files.cpp).
void saveSplashpackAndGeo(BakedExport& bk);
void writeVramFile(BakedExport& bk);
void writeSpuFile(BakedExport& bk);
void fillMemoryStats(BakedExport& bk);

}  // namespace baked_export

}  // namespace splashpack_detail

}  // namespace splash
