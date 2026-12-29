// Baked backgrounds for Fixed cameras: which objects a bake takes in, the
// camera as psxsplash projects it, the depth layers cut from a render, the
// bake files, and the tiles the exporter packs into VRAM. The render itself
// is the editor's (src/viewport); everything here is plain data.
#pragma once

#include <array>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <map>
#include <set>
#include <optional>
#include <string>
#include <vector>

#include "navregion.hh"
#include "scene.hh"
#include "texture.hh"

namespace splash {

// psxsplash's screen and projection centre.
constexpr int kBgWidth = 320, kBgHeight = 240;
constexpr float kBgCenterX = 160.f, kBgCenterY = 120.f;
// Layer tiles are cut on this grid; a cell with no occluder pixel has none.
constexpr int kBgLayerTile = 16;
// The most depth one layer tile's pixels span: about a character's depth, so
// a character is never behind a tile it stands in front of by more than that.
constexpr float kBgLayerSpanMetres = 0.5f;
// Layer tiles one background may draw: each is a sprite and a TPage every
// frame. Over it the export keeps the tiles with the most pixels and warns.
constexpr int kBgMaxLayerTiles = 1024;

// Objects a script can reach by name: object name -> the project path of a
// script (scene, object or trigger script, active objects only) that has it
// as a quoted string ("Crate" or 'Crate'), as Entity.Find takes it.
// `luaSource` gives a script's Lua text, "" when it cannot be read.
using ScriptNames = std::map<std::string, std::string>;
ScriptNames scriptNamedObjects(const Scene& scene, const std::vector<FlatObject>& flats,
                               const std::function<std::string(const std::string&)>& luaSource);

// Names of the objects a cutscene or animation track moves, turns, switches
// or scrolls the UVs of.
std::set<std::string> trackTargets(const Scene& scene);

// Objects the game stops drawing while a background shows, because the bake
// drew them: active static meshes with no script, skin, agent, player or
// interactable or hit box, not named by a script (`named`), not moved or switched by a
// cutscene or animation, shown from the start, not a Dynamic collider, and
// not set to Keep 3D.
std::vector<bool> bakedObjects(const Scene& scene, const std::vector<FlatObject>& flats, const ScriptNames& named);

// A Fixed camera as psxsplash sees it. Unity world point p (Y up) is at
// SX = 160 + H * dot(right, d) / dot(forward, d), SY = 120 - H * dot(up, d) / dot(forward, d)
// and SZ = dot(forward, d) * 4096 / gteScaling, with d = p - position.
struct BgCamera {
    Vec3 position;
    Vec3 right, up, forward;  // unit, Unity world space
    float h = 120;
    float gte = 100;
};
BgCamera bgCamera(const FlatObject& fo, float gteScaling);
struct BgScreenPoint {
    float x = 0, y = 0, sz = 0;
};
// False behind the camera.
bool bgProject(const BgCamera& c, Vec3 world, BgScreenPoint* out);
// The GL clip matrix (column-major) a bake draws with: GL space (Unity with
// Z negated) to clip space, matching bgProject. NDC x is
// (SX + 0.5 - 160) / 160 and NDC y (120 - SY - 0.5) / 120, so a whole SX
// lands on a pixel centre as the PS1 rasteriser samples; depth runs from
// zn to zf metres.
std::array<float, 16> bgClipMatrix(const BgCamera& c, float zn, float zf);
// Vertical field of view in degrees for an H, and back.
float fovForH(int h);
int hForFov(float degrees);

// The record psxsplash reads: position 20.12 in its space (Y down), the
// world-to-view rotation rows 4.12, Camera angles (1024 = 180 degrees).
struct BgEngineCamera {
    std::array<int32_t, 3> position{};
    std::array<int16_t, 9> rotation{};
    std::array<int16_t, 3> angles{};
    uint16_t h = 120;
};
BgEngineCamera bgEngineCamera(const BgCamera& c, Quat worldRotation);
// The camera exactly as the record puts it on the console (position and
// rotation rounded to 4.12, H to a whole number), for a bake that lines up
// with the game to the pixel.
BgCamera bgCameraAsEngine(const BgCamera& c, Quat worldRotation);

// psxsplash's own arithmetic, for a bake that lands where the console draws:
// an object as the exporter writes it (20.12 position, 4.12 rotation with
// the Y flip), a mesh vertex as it writes it, and the engine's fixed-point
// path to the screen (camera translation, object translation and rotation
// through the GTE, each step floored, then RTPS). The engine's floors put a
// corner up to about 2.5 px up and left of the exact projection.
std::array<int32_t, 9> psxRotation(Quat q);
struct BgFixedObject {
    std::array<int32_t, 3> pos{};
    std::array<int32_t, 9> rot{};
};
BgFixedObject bgFixedObject(const FlatObject& fo, float gte);
std::array<int16_t, 3> bgFixedVertex(Vec3 meshLocal, Vec3 lossyScale, float gte);
struct BgFixedPoint {
    int sx = 0, sy = 0, sz = 0;
};
// False when the GTE cannot project it faithfully (SZ under H / 2, where its
// divide overflows): draw that triangle with bgClipMatrix instead.
bool bgEngineProject(const BgEngineCamera& cam, const BgFixedObject& o, std::array<int16_t, 3> v, BgFixedPoint* out);

// Layer tiles. A bake keeps, per pixel, the depth of what could cover a
// character (occluderDepth: 0 for sky and ground, which never do). The export
// cuts it into 16x16 cells and splits each cell's pixels by depth into tiles
// whose depths lie within kBgLayerSpanMetres of their nearest; each tile is a
// cutout sprite at its own ordering table bucket, that nearest depth. One
// bucket per tile instead of per band of the whole screen is what lets a
// character stand next to a wall without the wall's farther pixels covering it.
struct BgLayerTile {
    int x = 0, y = 0;           // screen position of the cell
    int nearSZ = 0, farSZ = 0;  // GTE depth of its nearest and farthest pixel
    int pixels = 0;
    std::vector<uint8_t> mask;  // kBgLayerTile squared, top row first, 1 = this tile's pixel
};
// `ground` marks pixels of upward-facing surfaces: they stay in the image only
// (a floor never covers a character standing on it). Depths are rounded to
// 1..65535.
std::vector<uint16_t> occluderDepth(const std::vector<float>& sz, const std::vector<uint8_t>& ground);
// At most `maxPerCell` tiles a cell (0: none): over that, the two depth runs
// with the smallest gap merge, the merged tile at the nearer depth. `spanSZ`
// is kBgLayerSpanMetres in GTE units. Cells in row order, near to far within one.
std::vector<BgLayerTile> cutLayerTiles(const std::vector<uint16_t>& depth, int maxPerCell, int spanSZ);
int layerSpanSZ(float gteScaling);
// Upward-facing pixels from depth alone: each pixel's view position from SZ,
// the normal from its neighbours, up if its world Y is over 0.7.
std::vector<uint8_t> groundPixels(const std::vector<float>& sz, const BgCamera& c);
// Of the upward-facing pixels (`tops`, their depth, 0 for the others), puts into
// `depth` the ones a character can only be behind, as a table's: higher than
// a floor somebody may stand on (`standable`, a flag per region of `nav`) and a
// step or more above or below every such floor.
void addTops(std::vector<uint16_t>* depth, const std::vector<uint16_t>& tops, const BgCamera& c, const NavMesh& nav,
             const std::vector<bool>& standable, float maxStepHeight);

// A Full quality bake (BakeQuality::Full) renders kBgSupersample times the
// screen each way and filters it down.
constexpr int kBgSupersample = 4;
// A light as the exporter bakes it into vertex colours (splashpack's
// collectLights and bake()): on an object active in the hierarchy and
// enabled, runtime ones included, since the picture cannot be lit later.
// `color` is colour times intensity; spot cones as cosines of the half
// angles (inner 0.8 of the outer unless set).
struct BgLight {
    LightKind kind = LightKind::Point;
    Vec3 position, forward;
    Vec3 color;
    float cosOuter = 0, cosInner = 1;
};
std::vector<BgLight> bgBakeLights(const std::vector<FlatObject>& flats);
// Each factor x factor block of `rgba` (w x h floats, 4 a pixel, 0..1) to
// its mean, rounded to 8 bits: (w / factor) x (h / factor) RGBA bytes, rows
// in the order given, alpha 255.
std::vector<uint8_t> bgDownsample(const std::vector<float>& rgba, int w, int h, int factor);
// What the bake was made of: the camera, its settings, the scene's fog and
// ambient colour (black adds nothing), and
// every baked object's mesh, materials, colours and transform, plus the
// lights that colour them, and the camera's bake quality (Ps1 leaves the
// value as it was before the option). `fileHash` hashes a project file's bytes (0 when
// unreadable). A different value means the scene changed since the bake.
uint32_t bakeHash(const Scene& scene, const std::vector<FlatObject>& flats, const FlatObject& camera, const ScriptNames& named,
                  const std::function<uint32_t(const std::string&)>& fileHash);
std::string hashHex(uint32_t h);

// A bake on disk: <stem>.bgbake (JSON) beside <stem>.png (the image) and
// <stem>.depth (occluderDepth, 320x240 little-endian uint16, top row first) and
// <stem>.tops (the same for the upward-facing pixels occluderDepth leaves out).
struct BgBake {
    int width = kBgWidth, height = kBgHeight;
    std::string image, depth;  // file names beside the .bgbake
    std::string tops;          // too; empty in a bake from before there were any
    std::string hash;          // hashHex(bakeHash(...)) when baked
    int h = 120;
    int occluders = 0;         // pixels with a depth
};
// Writes the files; `rgba`, `depth` and `tops` are top row first.
void writeBake(const std::filesystem::path& file, const BgBake& bake, const std::vector<uint8_t>& rgba,
               const std::vector<uint16_t>& depth, const std::vector<uint16_t>& tops);
// Throws std::runtime_error with the reason when it cannot be read.
BgBake readBake(const std::filesystem::path& file);
// The image and the occluder depth of each pixel, as loaded from the bake's files.
struct BgBakePixels {
    Image image;                  // bottom-up like every Image
    std::vector<uint16_t> depth;  // top row first
    std::vector<uint16_t> tops;   // too; empty when the bake has none or its file is gone
};
BgBakePixels readBakePixels(const std::filesystem::path& file, const BgBake& bake);
// The project path a Fixed camera's bake goes to: bakes/<scene>-<object>.bgbake.
std::string bakePathFor(const std::string& sceneStem, const std::string& objectName);

// Brings the whole image down to one palette (entry 0 is the transparent word, for the layer sheets) and
// returns it. Tiles and sheets cut from the image afterwards convert exactly with that palette: the same
// texel is the same colour in all of them, so no edge between them shows. 16 bpp: no palette, no change.
std::vector<uint16_t> quantizeBackground(Image* image, BitDepth depth);

// One sprite of a background: its screen rect and its texels (cutout where
// alpha is 0).
struct BgTileImage {
    int x = 0, y = 0;
    Image image;
};
// The image as 256- and 64-wide columns the full height.
std::vector<BgTileImage> backgroundTiles(const Image& image);
// The layer tiles' texels packed into cutout sheets 256 wide, 16 tiles a row
// and at most 256 tall (one texture page); `at` gets each tile's sheet and
// top-left texel.
struct BgSheetSpot {
    int sheet = 0, u = 0, v = 0;
};
std::vector<Image> layerSheets(const Image& image, const std::vector<BgLayerTile>& tiles, std::vector<BgSheetSpot>* at);

}  // namespace splash
