#pragma once

// Shared by the files that make up the splashpack writer. Everything here
// was file-local to core/splashpack.cpp.

#include <algorithm>
#include <array>
#include <cfloat>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <deque>
#include <fstream>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <sstream>
#include <tuple>

#include "audio.hh"
#include "background.hh"
#include "binwriter.hh"
#include "blocks.hh"
#include "budget.hh"
#include "bvh.hh"
#include "decal.hh"
#include "facing.hh"
#include "font.hh"
#include "luacompile.hh"
#include "luascan.hh"
#include "navregion.hh"
#include "particles.hh"
#include "path.hh"
#include "reverb.hh"
#include "rooms.hh"
#include "shadow.hh"
#include "skin.hh"
#include "splashpack.hh"
#include "strings.hh"
#include "terrain.hh"
#include "texture.hh"
#include "vrampacker.hh"
#include "walkin.hh"
#include "worldstream.hh"

namespace splash {

namespace fs = std::filesystem;

namespace splashpack_detail {

struct PsxVert {
    int16_t vx, vy, vz, nx, ny, nz;
    uint8_t u, v, r, g, b;
    int16_t snx = 0, sny = 0, snz = 0;  // shine: the normal under the object's scale, 4.12, PSX axes
};

struct PsxTri {
    PsxVert v[3];
    int textureIndex;             // -1 = untextured
    bool shine = false;           // drawn again through the object's reflection texture (Tri flag 0x4)
    bool decal = false;           // a decal piece (core/decal.hh): Tri flag 0x8
    Blend blend = Blend::Opaque;  // Tri flag 0x10, and the GPU's blend mode in the two bits above it
    uint32_t normals12[2] = {};   // v1's and v2's normals, 20 bits each (packVertexNormal), 0 = v0's for all three
};

struct Color {
    float r = 0, g = 0, b = 0;
};

struct SceneLight {
    LightKind kind;
    Vec3 position, forward;
    float r, g, b, intensity, spotAngle, innerSpotAngle;
};

// A terrain as psxsplash's terrain table holds it (src/mesh/terrain.hh there).
struct HeightmapOut {
    int cells = 0;                     // per side, a multiple of 16
    int32_t originX = 0, originZ = 0;  // the grid's corner from the object, raw units
    int32_t cellX = 0, cellZ = 0;      // 1/65536 raw units
    std::vector<int16_t> heights;      // (cells + 1)^2, raw units, Y down
    std::vector<uint8_t> colours;      // (cells + 1)^2, an index in palette
    std::vector<uint8_t> layers;       // cells^2
    struct Layer {
        std::array<std::array<uint8_t, 3>, 256> palette{};
        int texture = -1;  // in finalTextures once they are packed, -1 untextured
    };
    std::vector<Layer> layer;
    int tileShift = 0;   // a texture copy spans 1 << tileShift cells
    int lodCells = 0;    // quads of one cell are drawn up to here
    int quadBudget = 0;  // quads a frame the engine stays under where it can
    int maxQuads = 0;    // most quads a frame
};

struct ExpObject {
    const FlatObject* flat;
    const Object* obj;
    const MeshComponent* mc;
    const Mesh* mesh;
    std::vector<PsxTexture*> textures;  // per-material list as built, before packing
    std::vector<PsxTri> tris;
    std::vector<PsxTexture*> finalTextures;   // deduplicated, after packing
    std::vector<int> vertexBone;              // skinned only: bone per mesh vertex
    std::vector<uint8_t> triBones;            // skinned only: bone per Tri vertex, Tri order
    std::vector<Vec3> triPositions;           // mesh-space corners of each Tri, Tri order (BVH input)
    std::vector<DecalTriangle> drawn;         // each Tri as decals see it, wound as drawn; emptied by addDecals
    bool dynamicLit = false;                  // runtime point lights are applied on the console
    bool dynamicLitSmooth = false;            // per vertex instead of per triangle
    std::optional<Bounds> pieceBounds{};      // streaming cut this object: mesh-space bounds of its part
    const Shine* shine = nullptr;             // the shine the object draws (its first shiny material's)
    PsxTexture* shineTexture = nullptr;       // its reflection texture, every texel STP
    std::shared_ptr<HeightmapOut> heightmap;  // a terrain the engine draws from its grid; it has no tris
    float surfaceHideFrom =
        0;  // a decal's: all it lies on is gone from here on (MeshComponent::lodHideFrom), 0 = never
};

// From how many metres nothing of e is drawn, 0 = never. A decal without a mesh
// of its own goes with what it lies on.
inline float hideFrom(const ExpObject& e) {
    return e.mc->lodHideFrom > 0 ? e.mc->lodHideFrom : e.mesh->positions.empty() ? e.surfaceHideFrom : 0;
}

// A runtime point light (light table, v24). Scene order is table order, which
// decides which four light a crowded mesh (MAX_LIGHTS_PER_MESH).
struct RuntimeLight {
    const FlatObject* flat;
    const LightComponent* light;
};
constexpr int kMaxSceneTerrains = 4;    // MAX_SCENE_TERRAINS in psxsplash terrain.hh
constexpr size_t kMaxSceneLights = 16;  // MAX_SCENE_LIGHTS in psxsplash lightmath.hh
// psxsplash screenfx.cpp kMaskY: its dither masks (32 words) and CLUT (16) at x 960..1007, rows 456-463.
constexpr int kScreenFxMaskY = 456;
constexpr size_t kMaxLightsPerMesh = 4;  // MAX_LIGHTS_PER_MESH
constexpr size_t kSpuStart = 0x1010;     // SPU_RAM_START in psxsplash audiomanager.hh

// One region of the stream table: (object index, triangle count) per part, in
// .geo order.
struct StreamRegionOut {
    stream::Box bounds;
    uint32_t byteSize, firstSector;
    std::vector<std::pair<uint16_t, uint16_t>> objects;
};

// ---- UI (uisystem.cpp)

constexpr int kUiMaxCanvases = 24, kUiMaxElements = 256, kUiMaxFonts = 3, kUiTextMax = 63;

// Anchors are stored as bytes, a = byte / 256 of the screen, so 1.0 can only
// be 255 and lands short of the edge. The rounding error of each anchor at
// the project resolution goes into the stored offsets, so the element lands
// on the pixel the scene file asks for.
struct BakedAxis {
    uint8_t amin, amax;
    int16_t pos, size;
};

// ---- cutscenes and animations (cutscene.hh, animation.hh, splashpack.cpp in psxsplash)

constexpr int kMaxCutscenes = 16, kMaxCutsceneTracks = 16, kMaxAnimTracks = 8, kMaxKeyframes = 64, kMaxAudioEvents = 64,
              kMaxSkinEvents = 16;

// A cutscene or an animation. The two share the track, keyframe and skin event
// layouts; an animation has no audio events and a shorter header.
struct Sequence {
    const std::string& name;
    int durationFrames;
    const std::vector<CutsceneTrack>& tracks;
    const std::vector<CutsceneAudioEvent>* audioEvents;  // null for an animation
    const std::vector<SkinAnimEvent>& skinEvents;
};

// A skinned mesh in skin table order, with its clip names in clip order.
struct SkinTarget {
    std::string object;
    std::vector<std::string> clips;
};

// psxsplash render buffer sizing. Fragment bytes are a 4-byte chain word plus
// the psyqo primitive: GouraudTriangle 6 words, GouraudTexturedTriangle 9,
// Rectangle 3, Sprite 4, Line 3, TPage 1, TexturedQuad 9, MaskControl 1 and
// psxsplash screenfx.cpp's one-word TexWindow.
// The scene with each mesh's levels of detail as nameless children of its object
// (MeshComponent::lodLevel), or nothing when it has none. Problems go in res.
std::optional<Scene> expandLods(const Scene& scene, const fs::path& root, ExportResult& res);
// Whether e is a farther version of another object: drawn in place of it.
inline bool isLodVersion(const Object& o) { return o.mesh && o.mesh->lodLevel > 0; }
// Whether e has levels of detail, or is one.
inline bool hasLods(const ExpObject& e) {
    return isLodVersion(*e.obj) || (e.mc && (!e.mc->lods.empty() || e.mc->lodHideFrom > 0));
}
// Adds up what `cost` says of each object, an object with levels of detail
// counted once, at its most expensive version.
uint64_t sumDrawn(const std::vector<ExpObject>& objs, const std::function<uint64_t(size_t)>& cost);

constexpr uint32_t kFragGouraudTri = 28, kFragTexturedTri = 40, kFragRect = 16, kFragSprite = 20, kFragLine = 16,
                   kFragTPage = 8, kFragTexturedQuad = 40, kFragMaskControl = 8, kFragTexWindow = 8;
// The screen psxsplash draws: the pack's video mode byte is 0, 320x240 progressive
// and double buffered (psxsplash screenmode.hh screenModeFor).
constexpr int kScreenW = 320, kScreenH = 240;
// A triangle crossing the near plane is split up to MAX_SUBDIV_DEPTH (5) times,
// up to 32 pieces. How many cross it in one frame is not known here; this
// allowance (16 such triangles, textured and fogged) is a guess, which is why
// the editor also shows the peak psxsplash measures while playing.
constexpr uint32_t kNearPlaneAllowance = 16 * 31 * (kFragGouraudTri + kFragTexturedTri);

// Paths (core/path.hh): Lua files the export makes, by their virtual paths.
// Strings (core/strings.hh): the strings library, loaded first so every script
// sees _G.Strings when it runs. Timeline events (core/timelineevents.hh): the
// scene's event names, loaded next so every script sees _G.TimelineEvents.
struct GeneratedLua {
    std::map<std::string, std::string> files;
    std::string library, host, hostUser, strings, events;
};

uint8_t shineStrengthByte(float s);

void setAllStp(PsxTexture& t);

std::string truncateUtf16(const std::string& s, size_t units);

std::string readFile(const fs::path& p);

Color bake(Vec3 vertex, Vec3 normal, const std::vector<SceneLight>& lights, Color ambient);

SceneLight sceneLight(const FlatObject& fo);

std::vector<Color> meshColors(const FlatObject& fo, const MeshComponent& mc, const Mesh& m,
                              const std::vector<SceneLight>& lights, Color ambient);

// A PSX-axes unit normal as psxsplash vertexnormal.hh packs it, x and y in 7 bits and z in 6, signed, x
// lowest; and the 4.12 the engine unpacks it to.
struct PackedNormal {
    uint32_t bits;
    int16_t x, y, z;
};
PackedNormal packVertexNormal(Vec3 n);
PsxVert toPsxVertex(Vec3 vertex, float gte, Vec3 normal, Vec2 uv, int width, int height, Color c);

void buildTris(ExpObject& e, float gte, const std::vector<SceneLight>& lights, Color ambient, ExportResult& res);

// Whether fog on this texture goes through the mask CLUT of its depth (Tri
// flag 0x2), which leaves its transparent texels alone.
inline bool foggedByMask(const PsxTexture& tex, const VramLayout& vram) {
    return tex.cutout && tex.hasPalette &&
           ((tex.bitDepth == BitDepth::Bpp4 && vram.fogMaskClut4 >= 0) ||
            (tex.bitDepth == BitDepth::Bpp8 && vram.fogMaskClut8 >= 0));
}

// Why psxsplash cannot draw the object's terrain from its grid, empty when it
// can: it is exported as a mesh then.
std::string heightmapProblem(const ExpObject& e, const TerrainComponent& t, float gte);
// Fills e.heightmap from the terrain's grid, and e.drawn for the decals on it.
// `colours`: of the terrain mesh's vertices, which are the grid's points.
void buildHeightmap(ExpObject& e, const TerrainComponent& t, float gte, const std::vector<Color>& colours);
size_t heightmapBytes(const HeightmapOut& h);

bool lightReaches(const RuntimeLight& rl, const Mat34& m, const Bounds& local);

// A world box as 6 fp12 words, min then max, Y down.
void writeWorldBox(BinWriter& w, const Vec3& mn, const Vec3& mx, float gte);
// The box round `local` as `m` puts it in the world.
void worldBox(const Mat34& m, const Bounds& local, Vec3* lo, Vec3* hi);
void writeWorldAabb(BinWriter& w, const Mat34& m, const Bounds& local, float gte);

// Where an object's triangles can be, for everything that culls or lights by
// a box: its (cut) mesh bounds through its transform, or, for one that faces
// the camera, the world box of every way it can turn, with no transform left.
std::pair<Mat34, Bounds> drawnBounds(const ExpObject& e);

// The triangles' corners as the BVH, the rooms and the streaming take them:
// the mesh-space ones with the object's transform, or, for one that faces the
// camera, three points per triangle spanning the box it turns in, already in
// world space (kept in `store`).
struct CullPoints {
    Mat34 toWorld;
    const std::vector<Vec3>* points;
};
CullPoints cullPoints(const ExpObject& e, std::deque<std::vector<Vec3>>& store);

void writeRotation(BinWriter& w, Quat q);

Vec3 findCamPoint(Vec3 origin, float height, const std::vector<ExpObject>& exporters);

void planStreaming(const Scene& scene, std::vector<ExpObject>& exporters, std::vector<bool>& streamed,
                   std::vector<StreamRegionOut>& regions, const std::vector<std::string>& luaSources,
                   const std::vector<const FlatObject*>& interactables, float gte, ExportResult& res);

std::string truncateBytes(const std::string& s, size_t bytes);

void stripUnknownElements(std::vector<UICanvas>& canvases, ExportResult& res);

uint8_t rgbByte(float c);

BakedAxis bakeAxis(float amin, float amax, int pos, int size, int res);

void writeUi(BinWriter& w, size_t tableOffsetPos, const std::vector<UICanvas>& canvases,
             const std::vector<std::vector<PsxTexture*>>& uiTextures, const std::vector<FontSheet>& sheets,
             const std::vector<std::array<int, 2>>& fontVram, const std::map<std::string, int>& fontIndex,
             const VramSettings& vs, const std::vector<std::vector<int>>& uiSheets,
             const std::vector<SpriteSheet>& spriteSheets, const std::vector<PsxTexture*>& spriteTextures,
             const std::vector<uint32_t>* fontDataOffsets = nullptr);

void writeSequences(BinWriter& w, size_t tableOffsetPos, const std::vector<Sequence>& cutscenes, bool animation,
                    const std::vector<std::string>& objectNames, const std::set<std::string>& offObjectNames,
                    const std::vector<std::string>& clipNames, const std::vector<SkinTarget>& skinTargets,
                    const std::vector<UICanvas>& canvases, const std::vector<std::string>& lightNames,
                    const std::vector<std::string>& particleNames, int roomCount,
                    const std::vector<TimelineEvent>& events, const VramSettings& vs, float gte, ExportResult& res);

uint32_t orderingTableNeed(const Scene& scene, const std::vector<ExpObject>& objs, float gte,
                           const std::vector<Vec3>& eyes, float eyeAbove);

uint32_t clutCycleBumpBytes(const VramLayout& vram);

// Bytes a frame's primitives take: the world's triangles, all of them, and the UI.
struct BumpNeed {
    uint64_t world, ui;
};
BumpNeed bumpAllocatorNeed(const Scene& scene, const std::vector<ExpObject>& objs, const std::vector<bool>& streamed,
                           uint64_t streamTris, const std::vector<UICanvas>& canvases, const VramLayout& vram,
                           const std::function<const FontSheet*(const std::string&)>& font);

uint32_t screenLayersBumpBytes(const Scene& scene, bool lua, bool screenTracks);

size_t writeSpriteTable(BinWriter& w, size_t tableOffsetPos, const std::vector<SpriteSheet>& sheets,
                        const std::vector<PsxTexture*>& textures);

ExportResult exportSplashpackPaths(const Scene& scene, const fs::path& root, const fs::path& out,
                                   const ExportOptions& options, const StringsBake& sb);

ExportResult exportSplashpackBaked(const Scene& scene, const fs::path& root, const fs::path& out,
                                   const ExportOptions& projectOptions, const GeneratedLua* gen);

}  // namespace splashpack_detail

using namespace splashpack_detail;

}  // namespace splash
