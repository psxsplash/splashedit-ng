// Scene IR: what the editor edits and the exporter consumes. See
// docs/scene-format.md for the file format.
#pragma once

#include <algorithm>
#include <array>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "unitymath.hh"

namespace splash {

enum class BitDepth : uint8_t { Bpp4 = 4, Bpp8 = 8, Bpp16 = 16 };
// Painted: the mesh component's own painted layer (MeshComponent::paint).
enum class VertexColorMode : uint8_t { Baked, Flat, Mesh, Painted };
enum class ColliderKind : uint8_t { None, Static, Dynamic };
enum class LightKind : uint8_t { Directional, Point, Spot };
enum class DynamicLighting : uint8_t { Auto, On, Off, Smooth };
// A shadow under the object on the console (core/shadow.hh).
enum class ShadowMode : uint8_t { Off, Blob, Silhouette };
// A mesh drawn turned to the camera on the console (core/facing.hh): about
// world Y only, or on every axis.
enum class Facing : uint8_t { None, Upright, Full };
enum class SceneType : uint8_t { Exterior = 0, Interior = 1 };
enum class NavPartition : uint8_t { Watershed = 0, Monotone = 1, Layer = 2 };

// Keys in a file that this build does not know: (key, value as JSON text) in
// file order. Saving writes them back after the known keys.
using ExtraKeys = std::vector<std::pair<std::string, std::string>>;

// Scene and mesh file format version this build reads and writes.
constexpr int kFormatVersion = 1;

// How a shine overlay meets what is under it: added (chrome, glass,
// highlights), or averaged 50/50 with it (paint, which keeps its colour).
enum class ShineBlend : uint8_t { Add = 0, Half = 1 };

// Environment-mapped reflection (psxsplash shinemath.hh): the console draws
// the material, then the same triangles again through `texture`, with UVs
// from the vertex normals as the camera sees them (the top of the image is
// what faces up), at `strength`. Off while `texture` is empty.
struct Shine {
    std::string texture;    // project-relative path, empty = no shine
    float strength = 0.5f;  // 0..1, the overlay at full is the image as is
    ShineBlend blend = ShineBlend::Add;
};

// How a material or a UI element is drawn over what is behind it: opaque, or
// one of the PS1's four semi-transparency modes (B behind, F in front):
// (B + F) / 2, B + F, B - F, B + F / 4. The console blends an untextured
// primitive everywhere and a textured one only at its texels with STP (bit
// 15) set.
enum class Blend : uint8_t { Opaque = 0, Half = 1, Add = 2, Subtract = 3, AddQuarter = 4 };

struct Material {
    std::string texture;  // project-relative path, empty = untextured
    std::array<float, 4> color{1, 1, 1, 1};
    Shine shine;
    ExtraKeys extra;
    // Texture bit depth for this material; unset = the mesh component's.
    // Last and defaulted, so {texture, color, extra} initialisers stay as they are.
    std::optional<BitDepth> bitDepth = std::nullopt;
    // Textures of materials with the same group, depth (4 or 8 bpp) and cutout
    // share one palette, one CLUT in VRAM. Empty = its own palette; ignored at
    // 16bpp. After bitDepth for the same reason.
    std::string paletteGroup = {};
    // Drawn semi-transparent (splashpack Tri flag 0x10). Its texture gets STP
    // on every texel it draws, unless its palette sidecar sets STP on colours
    // of its own: then only those blend, and black is drawn one step off black.
    Blend blend = Blend::Opaque;
};

// The clips a skin may carry: SKINMESH_MAX_CLIPS in psxsplash skinmesh.hh.
// psxsplash kept 16 before splashpack v31; a pack with a skin of more than
// kSkinMaxClipsV28 clips is written as v31, with the v30 header. A psxsplash
// that refuses packs newer than it knows refuses that one before v31; an
// older one checks only a minimum version, so it loads such a pack and
// misreads the skin.
constexpr int kSkinMaxClips = 32;
constexpr int kSkinMaxClipsV28 = 16;

// Skinned mesh: a named clip set played by SkinnedAnim.Play. Requires a mesh
// component whose .mesh carries a skeleton.
struct SkinComponent {
    std::vector<std::string> clips;  // project-relative .anim paths, at most kSkinMaxClips
    // Model files (project-relative) whose animations the skin plays besides
    // its own model's: each one's clips are imported onto the skin's skeleton
    // by joint name, with the import settings of the skin's model, into
    // clips/<file>/ beside the model's meshes (see editor::addClipSources), and imported
    // again when either file is. Written only when there are any.
    std::vector<std::string> clipSources;
    int fps = 15;  // bake rate, 1..30
    ExtraKeys extra;
};

// A simpler version of a mesh, drawn in its place from `from` metres away
// (measured to the object's bounds) up to where the next one starts.
struct LodLevel {
    std::string mesh;  // project-relative path to a .mesh, with the object's materials
    float from = 20;
    bool untextured = false;  // each material's average colour in place of its texture
    ExtraKeys extra;
};
constexpr size_t kMaxLodLevels = 3;  // psxsplash LOD_MAX_VERSIONS, less the object's own mesh

struct MeshComponent {
    std::string mesh;  // project-relative path to a .mesh
    std::vector<Material> materials;
    BitDepth bitDepth = BitDepth::Bpp8;
    VertexColorMode vertexColors = VertexColorMode::Baked;
    std::array<uint8_t, 3> flatColor{128, 128, 128};
    // Vertex colours painted in the Scene view: one RGB per vertex of the
    // .mesh, in its vertex order, exported as is in Painted mode when its
    // size matches the mesh (Baked lighting otherwise). Kept when the mode
    // changes, so going back to Painted shows it again; empty when never
    // painted. The scene file holds it as "paintColors" (encodeVertexPaint),
    // only when not empty.
    std::vector<std::array<uint8_t, 3>> paint;
    bool smoothNormals = true;
    int uvOffsetMaterial = 0;
    // Auto: lit by runtime lights whose range reaches the mesh bounds.
    DynamicLighting dynamicLighting = DynamicLighting::Auto;
    ShadowMode shadow = ShadowMode::Off;
    float shadowSize = 0.5f;    // blob radius on the floor, metres
    float shadowDarkness = 60;  // percent taken off the floor at the centre
    // A static mesh is baked into every Fixed camera's background and not
    // drawn while one shows; on, it stays 3D (it moves, or must sort with
    // the characters).
    bool keep3dInFixedCameras = false;
    // Loads not drawn and without its shadow, while the object still collides,
    // triggers and runs its script (Entity.SetVisible shows it).
    bool hidden = false;
    Facing facing = Facing::None;
    std::vector<LodLevel> lods;  // nearest first
    float lodHideFrom = 0;       // metres from which nothing of it is drawn; 0 = never
    int lodLevel = 0;            // not saved: 1.. on the objects the exporter makes of `lods`, -1 on theirs
    ExtraKeys extra;
};

// The bit depth a material's texture exports at: its own, else the component's.
inline BitDepth materialDepth(const MeshComponent& m, const Material& mat) { return mat.bitDepth.value_or(m.bitDepth); }
// The palette group a material's texture converts in: none at 16bpp.
inline std::string materialPaletteGroup(const MeshComponent& m, const Material& mat) {
    return materialDepth(m, mat) == BitDepth::Bpp16 ? std::string() : mat.paletteGroup;
}

struct ColliderComponent {
    ColliderKind kind = ColliderKind::None;
    bool platform = false;
    ExtraKeys extra;
};

struct ScriptComponent {
    std::string lua;
    ExtraKeys extra;
};

struct LightComponent {
    LightKind kind = LightKind::Point;
    std::array<float, 3> color{1, 1, 1};
    float intensity = 1;
    float range = 10;
    float spotAngle = 30;
    float innerSpotAngle = 0;
    bool enabled = true;
    // Point lights only: computed on the console (and switchable from Lua)
    // instead of baked into vertex colours.
    bool runtime = false;
    ExtraKeys extra;
};

// Nav mesh bake parameters, shared by PSXPlayer and PSXNavigationSettings
// (SplashEdit 2.4 defaults).
struct NavBakeSettings {
    float maxStepHeight = 0.35f;
    float walkableSlopeAngle = 46.0f;
    float cellSize = 0.05f;
    float cellHeight = 0.025f;
    int minRegionArea = 8;
    int mergeRegionArea = 20;
    float maxSimplifyError = 1.3f;
    float maxEdgeLength = 12.0f;
    NavPartition partition = NavPartition::Watershed;
    float detailSampleDist = 6.0f;
    float detailMaxError = 0.025f;
    float maxPlaneError = 0.15f;
};

// SplashEdit's Indoor / Terrain / Multi-Level bake presets. They set the ten
// region-building fields (cell size through max plane error) and never touch
// step height or slope.
enum class NavPreset : uint8_t { Indoor = 0, Terrain = 1, MultiLevel = 2 };
void applyNavPreset(NavBakeSettings& n, NavPreset p);
// Index of the preset whose ten fields all match `n` (within 1e-4), else -1.
int matchingNavPreset(const NavBakeSettings& n);

// PSXPlayer
struct PlayerComponent {
    float playerHeight = 1.8f;
    float playerRadius = 0.5f;
    float moveSpeed = 3.0f;
    float sprintSpeed = 8.0f;
    // Degrees per second at full stick (the engine default, 80 fp12 pi-units per
    // 30 fps frame); buttons turn at 70% of it. sprintToggle: a press starts
    // sprinting and a second press ends it, else it sprints while held.
    float turnSpeed = 105.46875f;
    bool sprintToggle = false;
    // How far a stick must be pushed (fraction of full deflection, 0.01..1)
    // before its directions count as buttons (Input.LSUP and the rest).
    float stickThreshold = 0.5f;
    NavBakeSettings nav;
    float jumpHeight = 2.0f;
    float gravity = 20.0f;
    ExtraKeys extra;
};

// PSXNavigationSettings: nav bake without a player.
struct NavigationComponent {
    float agentHeight = 1.8f;
    float agentRadius = 0.5f;
    NavBakeSettings nav;
    std::string spawnAnchor;  // object name; empty = this object
    ExtraKeys extra;
};

// What a Trigger tests the player against, psxsplash's triggershape::Shape.
enum class TriggerShape : uint8_t { Box, Sphere, Cylinder };

// PSXTriggerBox: an axis-aligned box (in world space, after the object's
// transform) whose Lua script gets enter/exit callbacks.
struct TriggerComponent {
    TriggerShape shape = TriggerShape::Box;
    // Before the object's transform. A sphere's diameter is x; an upright
    // cylinder's diameter is x and its height y.
    Vec3 size{1, 1, 1};
    std::string lua;  // empty = none
    // Reverb preset (core/reverb.hh) while the player is inside, 0 = the box
    // is not a reverb zone. The innermost zone wins over rooms and the scene.
    int reverb = 0;
    ExtraKeys extra;
};

// What a room does when the scene loads, by psxsplash's roommath::RoomState.
enum class RoomStart : uint8_t {
    Portals,  // drawn when the camera is in it or a portal leads there
    Hidden,   // not drawn until Room.SetVisible(room, true)
    Always,   // drawn every frame, portals or not
};

// A hit box: a shape on an object that other objects' hit boxes touch, for
// onCollision(self, other). Eight bits, psxsplash's HitBox::groups and ::hits.
constexpr int kHitGroups = 7;          // A to G, bits 0 to 6
constexpr uint8_t kHitsPlayer = 0x80;  // in `hits` only
struct HitBoxComponent {
    TriggerShape shape = TriggerShape::Box;
    Vec3 center{0, 0, 0};  // before the object's transform, as size (TriggerComponent)
    Vec3 size{1, 1, 1};
    uint8_t groups = 0;  // the groups it is in
    uint8_t hits = 0;    // the groups it hits: it gets onCollision for objects in them
    ExtraKeys extra;
};

// PSXRoom: a box (offset +- size/2 in the object's local space) whose
// static triangles render as one room. Rooms and portals together replace
// the BVH for static rendering when at least one Room exists.
struct RoomComponent {
    Vec3 size{1, 1, 1};
    Vec3 offset{};
    // Reverb preset (core/reverb.hh) while the camera is in the room, 0 =
    // the scene's.
    int reverb = 0;
    RoomStart start = RoomStart::Portals;
    ExtraKeys extra;
};

// PSXNavWalkoffZone: a box (+- size/2 in the object's local space). Nav
// boundary edges whose midpoint lies inside it let the player walk off.
struct WalkoffComponent {
    Vec3 size{1, 2, 0.5f};
    ExtraKeys extra;
};

// PSXPortalLink: a width x height rectangle in the object's local XY plane
// (normal = local +Z), joining two Room objects named by object name.
struct PortalComponent {
    std::string roomA, roomB;  // object names
    float width = 2.0f;
    float height = 3.0f;
    ExtraKeys extra;
};

// PSXAudioClip: an audio file (WAV, AIFF, MP3, Ogg Vorbis, FLAC) converted to SPU-ADPCM at export.
struct AudioComponent {
    std::string clip;      // project-relative audio file path, empty = no data
    std::string clipName;  // name Lua plays it by
    int sampleRate = 22050;
    bool loop = false;
    int defaultVolume = 100;  // 0 to 128, how loud playOnStart is up close
    // Plays from the object when the scene starts, as Audio.PlayAt would with
    // the distances below, without a script.
    bool playOnStart = false;
    bool trimLeadingSilence = false;
    // The clip's voices feed the reverb (psxsplash EON). Off for clips that
    // should stay dry wherever they play: UI sounds, music stingers.
    bool reverbSend = true;
    // How far playOnStart or a sound of Audio.PlayAt is heard, in metres: full volume up to the
    // first, silence from the second on. Always 0 <= near < far.
    float nearDistance = 2.0f;
    float farDistance = 12.0f;
    ExtraKeys extra;
};

// The furthest a clip's farDistance can be: the splashpack holds it as an unsigned 4.12.
inline float maxSoundDistance(float gteScaling) { return 15.99f * gteScaling; }
// In the editor Far stays more than Near: either one takes the other along.
inline constexpr float kSoundGap = 0.1f;
inline float maxNear(float most) { return std::max(most - kSoundGap, 0.0f); }
inline void setNear(AudioComponent& a, float v, float most) {
    a.nearDistance = v;
    a.farDistance = std::max(std::min(a.farDistance, most), v + kSoundGap);
}
inline void setFar(AudioComponent& a, float v) {
    a.farDistance = v;
    a.nearDistance = std::clamp(a.nearDistance, 0.0f, v - kSoundGap);
}

// PSXInteractable
struct InteractableComponent {
    float radius = 2.0f;
    // Measured from the object's bounds, so the area is a box grown by the
    // radius on every side; off, from the object's position (a sphere).
    bool box = false;
    int button = 14;  // pad bit, 14 = Cross
    bool repeatable = true;
    uint16_t cooldownFrames = 30;
    bool showPrompt = false;
    std::string promptCanvas;  // at most 15 bytes are stored
    bool lineOfSight = false;
    // Half-angle in degrees, 0..180, between the player's forward direction
    // and the object that still counts as facing it. Only used with lineOfSight.
    float facingAngle = 90.0f;
    ExtraKeys extra;
};

// PSXAgent: an NPC psxsplash moves along the nav regions (Agent.* in Lua).
// Waypoints are world positions; stateClips index the object's skin clips
// per AgentState (-1 = none).
constexpr int kAgentStates = 8;
constexpr int kAgentMaxWaypoints = 8;
extern const char* const
    kAgentStateNames[kAgentStates];  // Idle, Patrol, Seek, Flee, Attack, Wander, Investigate, Custom
struct AgentComponent {
    bool startEnabled = true;
    float moveSpeed = 2.0f;     // units per second
    float stopDistance = 0.5f;  // units
    bool vision = true;
    float visionRange = 8.0f;   // units, 0 = blind
    float fov = 90.0f;          // whole cone, degrees, (0, 360]
    int visionRegionDepth = 2;  // nav region hops, 0..8
    float hearingRange = 0.0f;  // units, 0 = deaf
    int alertTimeout = 90;      // frames, 0..65535
    std::vector<Vec3> waypoints;
    std::array<int, kAgentStates> stateClips{-1, -1, -1, -1, -1, -1, -1, -1};
    ExtraKeys extra;
};

// A height-field terrain. Its grid lives in a data file (the source of
// truth on disk, core/terrain.hh); the editor holds it in `heights` and
// `cellLayers` while the scene is open and writes it back on save. The
// object's mesh component carries the layer textures (material i = layer i,
// at most kTerrainMaxLayers) and how they export; core/terrain.hh builds the
// mesh both the exporter and the scene view use.
constexpr int kTerrainMaxLayers = 4;
constexpr int kTerrainMaxResolution = 256;     // cells per side
constexpr int kTerrainMaxMeshResolution = 64;  // exported as a mesh: 64 x 64 runs at about 12 fps
struct TerrainComponent {
    std::string data;              // project-relative .terrain file
    float sizeX = 32, sizeZ = 32;  // metres, centred on the object
    int tileCells = 4;             // layer textures repeat every this many cells
    int detailCells = 12;          // full detail this many cells around the camera (heightmap only)
    bool asMesh = false;           // export its triangles instead of the grid
    // Not saved in the scene: read from and written to `data`.
    int resolution = 0;               // cells per side, 0 = not loaded
    std::vector<float> heights;       // (resolution+1)^2, row z then column x, metres
    std::vector<uint8_t> cellLayers;  // resolution^2, layer per cell
    ExtraKeys extra;
};

// A curve through points (object space, in order): centripetal Catmull-Rom
// (core/path.hh). Followers (FollowPathComponent) ride it at `speed` metres
// per second; once stops at the end, loop starts over (an open path jumps
// back to its first point), ping-pong turns round at each end. Autostart
// starts its followers when the scene loads; Lua's Path table (generated by
// the exporter) starts, stops and queries it.
enum class PathMode : uint8_t { Once = 0, Loop = 1, PingPong = 2 };
struct PathComponent {
    std::vector<Vec3> points;
    bool closed = false;
    float speed = 2.0f;  // metres per second
    PathMode mode = PathMode::Loop;
    bool autostart = true;
    ExtraKeys extra;
};

// Rides a path. `path` names the object with the PathComponent. An object
// that also has an Agent walks it along the nav regions (Agent.MoveTo to
// points along the curve); any other object is moved by a looping animation
// the exporter bakes. speed 0 rides at the path's speed; startOffset is where
// on the path (0..1 of its length) the follower starts.
struct FollowPathComponent {
    std::string path;
    float speed = 0.0f;  // metres per second, 0 = the path's
    float startOffset = 0.0f;
    bool faceAlong = true;
    ExtraKeys extra;
};

// A fixed camera (Resident Evil, Final Fantasy VII): the editor renders its
// view once (Bake) into a background image and layer tiles; the game shows
// that instead of drawing the scene's static meshes (Background.Show).
// Looks along the object's +Z.
constexpr int kFixedCameraMaxLayers = 8;
// How a Fixed camera's bake is rendered. Ps1: as the Scene view draws it,
// lit by the exporter's vertex colours at the console's 320x240. Full: lit
// per pixel by every light with soft shadows, supersampled and filtered
// down to 320x240 (src/viewport/ps1view/bake.cpp).
enum class BakeQuality : uint8_t { Ps1, Full };
struct FixedCameraComponent {
    int h = 120;                          // projection distance (GTE H): 120 = 90 degrees tall
    int layers = 4;                       // most layer tiles per 16x16 cell (depth slices), 0..8; 0 = image only
    BitDepth bitDepth = BitDepth::Bpp16;  // 16 or 8
    bool showAtStart = false;
    BakeQuality quality = BakeQuality::Full;
    std::string bake;  // project-relative bake file (.bgbake), empty = not baked
    ExtraKeys extra;
};

// Billboard particles cut from a sprite sheet (core/particles.hh has the
// console's simulation, which the Scene view preview runs too). Spawned at the
// object's position: `rate` a second while playing, plus `burst` at once when
// it starts. Each lives `lifetime` seconds, starts at `velocity` (metres per
// second, in the object's space, so rotating the object aims it) plus a random
// +-`spread` per world axis, falls by `gravity` (metres per second per second,
// down) and fades from startColor to endColor (0.5 = the sheet's own colours,
// as UI images). One-shot emitters (loop off) emit for `duration` seconds.
// Lua and Blocks start and stop it by the object's name (Particles.Play).
struct ParticleEmitterComponent {
    std::string sheet;  // sprite sheet name
    std::string anim;   // an animation of that sheet, played over each particle's life; empty = `cell`
    int cell = 0;
    float rate = 10;        // particles per second
    int burst = 0;          // spawned at once by Play
    float lifetime = 1.5f;  // seconds
    Vec3 velocity{0, 2, 0};
    Vec3 spread{0.5f, 0.5f, 0.5f};
    float gravity = 2.0f;
    std::array<float, 3> startColor{0.5f, 0.5f, 0.5f};
    std::array<float, 3> endColor{0.5f, 0.5f, 0.5f};
    float size = 0.25f;            // metres, the billboard's width (its height follows the cell)
    std::optional<float> endSize;  // at the end of the life; unset = size throughout
    Blend blend = Blend::Opaque;
    int maxParticles = 32;  // the pool, allocated when the scene loads
    bool loop = true;
    bool autoplay = true;
    float duration = 1.0f;  // seconds, one-shot emitters only
    ExtraKeys extra;
};

// A decal: a box on its object (width x height in the object's local X and Y,
// depth along Z, all scaled by the object's scale) that projects a texture along
// the object's local -Z onto the static meshes under it. The exporter clips it
// to their triangles and ships the pieces as this object's own triangles
// (core/decal.hh); the engine draws them just in front of the surface.
struct DecalComponent {
    std::string texture;  // project-relative path, empty = nothing to draw
    float width = 1.0f;   // metres
    float height = 1.0f;
    float depth = 0.5f;                   // box thickness: surfaces within depth / 2 of the object's plane
    std::array<float, 3> color{1, 1, 1};  // times the surface's lighting under it
    ExtraKeys extra;
};

struct Transform {
    Vec3 position;
    Quat rotation;
    Vec3 scale{1, 1, 1};
};

struct Object {
    std::string name;
    bool active = true;       // exported at all; off leaves the object out of the pack
    bool startActive = true;  // exported objects only: shown and colliding when the scene loads
    // A spawn pool: the export writes this many copies of the object, all
    // inactive, for Scene.Spawn(spawnPoolName, ...) to hand out. 0 = not a pool.
    int spawnPool = 0;
    std::string spawnPoolName;  // empty = the object's name
    // Shown and colliding when the scene loads: a pool's copies never are.
    bool loadsActive() const { return startActive && spawnPool <= 0; }
    Transform transform;
    std::optional<MeshComponent> mesh;
    std::optional<ColliderComponent> collider;
    std::optional<ScriptComponent> script;
    std::optional<LightComponent> light;
    std::optional<PlayerComponent> player;
    std::optional<NavigationComponent> navigation;
    std::optional<TriggerComponent> trigger;
    std::optional<HitBoxComponent> hitBox;
    std::optional<RoomComponent> room;
    std::optional<WalkoffComponent> walkoff;
    std::optional<PortalComponent> portal;
    std::optional<InteractableComponent> interactable;
    std::optional<AudioComponent> audio;
    std::optional<SkinComponent> skin;
    std::optional<AgentComponent> agent;
    std::optional<TerrainComponent> terrain;
    std::optional<PathComponent> path;
    std::optional<FollowPathComponent> followPath;
    std::optional<FixedCameraComponent> fixedCamera;
    std::optional<ParticleEmitterComponent> particles;
    std::optional<DecalComponent> decal;
    std::vector<std::string> unknownComponents;  // components of an unknown type, as JSON text
    std::vector<Object> children;
    ExtraKeys extra;
    // A prefab instance: the project-relative path ('/' separators) of the
    // .prefab file its components and children come from. A saved instance
    // holds its name, active flags, transform and this link only; its
    // components and children are filled in from the file by resolvePrefabs
    // and never written back.
    std::string prefab;
    // resolvePrefabs filled this instance's content in from its file. Not
    // saved; false on an instance whose file is missing or unreadable.
    bool prefabResolved = false;
};

struct FogSettings {
    bool enabled = false;
    std::array<float, 3> color{0.5f, 0.5f, 0.6f};
    int density = 5;
    ExtraKeys extra;
};

// Memory card saves (Unity: the PSXData MemCard* fields). psxsplash's
// MemoryCardManager names a save region + product + the Lua key, shows the
// title in the BIOS memory card manager, and draws the icon beside it. Off,
// the pack carries no table and the console keeps the configuration of the
// last scene that had one (or its built-in BA / SLUS-00000 / PSXSPLASH).
// Every scene of a game should carry the same values, or saves made in one
// scene are not found from another.
struct MemCardSettings {
    bool enabled = false;
    std::string region = "BA";             // exactly 2 ASCII characters: BA America, BE Europe, BI Japan
    std::string product = "SLUS-00000";    // 1..10 ASCII characters
    std::string title = "PSXSPLASH SAVE";  // printable ASCII, at most 32 characters
    // Project-relative 16x16 images, 1..3 frames (2 or 3 animate). The frames
    // share one 16-colour palette; alpha below 0.5 is transparent. Empty = a
    // blank icon.
    std::vector<std::string> icons;
    ExtraKeys extra;
};

constexpr size_t kMemCardRegionLen = 2, kMemCardProductMax = 10, kMemCardTitleMax = 32, kMemCardIconsMax = 3;
constexpr int kMemCardIconSize = 16;
// psxsplash's filename is region + product + key, cut at 20 characters.
constexpr size_t kMemCardFilenameMax = 20;

// The psxsplash screen a scene runs at, the splashpack header byte videoMode.
// 640x480 is interlaced with one frame buffer: sharp text for title screens,
// menus and dialogue cards, at the cost of VRAM (the buffer covers x 0..639,
// y 0..479) and fill rate (a frame must finish within one field).
enum class VideoMode : uint8_t { W320x240 = 0, W640x480i = 1 };

constexpr int kSceneDefaultH = 120;  // psxsplash camera.hh m_projH
constexpr int kSceneMaxH = 1024;     // Camera.SetH's range

struct SceneSettings {
    float gteScaling = 100.f;
    VideoMode videoMode = VideoMode::W320x240;
    SceneType sceneType = SceneType::Exterior;
    FogSettings fog;
    // Light every Baked vertex starts from before the scene's lights are
    // added (the sum is still clamped to 0.8 a channel). Black, the default,
    // is not saved.
    std::array<float, 3> ambient{0.f, 0.f, 0.f};
    // psxsplash fades everything to the background colour over the last
    // eighth of the distance it draws to (the ordering table, or the fog wall
    // when nearer), so nothing pops in at the edge. Saved only when off: a
    // scene without the key reads as on.
    bool edgeFade = true;
    // The projection distance (Camera.SetH) psxsplash starts the scene with:
    // the field of view. 120 is the engine's own and is not saved; the engine
    // takes 1..1024 and the export refuses the rest.
    int projectionH = kSceneDefaultH;
    // Reverb preset (core/reverb.hh) where no room or zone sets one, and
    // whether CD music feeds the reverb too. Saved only when not the default.
    int reverb = 0;
    bool cdReverb = false;
    std::string networkId;
    std::string script;  // scene Lua file, empty = none
    // psxsplash render buffers: ordering table buckets and bump allocator
    // bytes per frame. 0 = computed by the exporter (ExportStats).
    int orderingTableSize = 0;
    int bumpAllocatorSize = 0;
    // Stream static scenery off the disc by region while playing (psxsplash
    // WorldStreamer), for worlds bigger than RAM. Regions are automatic.
    bool streamWorld = false;
    // Name of a UICanvas in this scene shown by psxsplash while the scene
    // loads (the loader pack, scene_<i>.loading). Empty = none. That canvas
    // is left out of the splashpack.
    std::string loadingCanvas;
    MemCardSettings memCard;
    // Key prefixes (e.g. "menu.") of the strings this scene fetches by a
    // computed name (Strings.Get(prefix .. n)): the generated Strings library
    // carries the keys the scene names plus every key starting with one of these.
    std::vector<std::string> stringPrefixes;
    // Sound banks (DiscSettings::banks) psxsplash loads with the scene, by name.
    std::vector<std::string> preloadBanks;
    ExtraKeys extra;
};

// Project-wide VRAM layout (Unity: Assets/PSXData.asset).
struct VramSettings {
    int resolutionX = 320, resolutionY = 240;
    bool dualBuffering = true;
    bool verticalBuffering = true;
    struct Area {
        int x, y, w, h;
    };
    std::vector<Area> prohibited;
};
// VRAM is 1024 x 512 16-bit words.
constexpr int kVramWidth = 1024, kVramHeight = 512;

// A project's VRAM settings file (vram.json, or `vram` in its project file,
// core/project_file.hh): only the prohibited areas are
// stored, as {"prohibited": [{"x":..,"y":..,"w":..,"h":..}]}; resolution and
// buffering are psxsplash's 320x240 dual vertical layout (a 640x480 scene's
// own layout is vramForScene). A missing or
// unreadable file reads as the defaults; entries that are not objects with
// four numbers are skipped; areas are clamped into VRAM with w, h >= 1.
// writeVramSettings returns false when the file cannot be written.
VramSettings readVramSettings(const std::filesystem::path& file);
bool writeVramSettings(const std::filesystem::path& file, const VramSettings& vs);
// One area clamped as readVramSettings clamps it.
VramSettings::Area clampVramArea(VramSettings::Area a);
// The VRAM layout a scene exports with: the project's prohibited areas and
// its 320x240 double buffer, or for a 640x480 scene one 640x480 buffer.
VramSettings vramForScene(const VramSettings& project, VideoMode mode);

// A custom font for UI text, rasterised at export. Either `source` (a TTF/OTF
// rasterised at `size` pixels per em) or `bitmap` (a 256-wide PNG of glyph
// cells from 0x20 in ASCII order, ink = alpha above 0.5) is set.
struct UIFont {
    std::string name;                      // what text elements refer to it by
    std::string source;                    // project-relative TTF/OTF
    int size = 16;                         // pixels per em
    std::string bitmap;                    // project-relative PNG
    int glyphWidth = 8, glyphHeight = 16;  // bitmap cells
    // Bitmap fonts without `advances`: every glyph a full cell wide, or else
    // each one's ink plus `gap` columns (0..16) of spacing.
    bool monospace = false;
    int gap = 1;
    // Bitmap fonts: per-character advance (0x20..0x7F). Empty = measured from
    // each cell's ink.
    std::vector<int> advances;
    // Keep 15 grey levels of ink (bitmap luma, TTF coverage) instead of one;
    // the text colour still tints them.
    bool greyLevels = false;
    // The project's font of this name, not the scene's own: loading takes the
    // definition from the project file and saving writes it there
    // (core/project_file.hh). The scene keeps a copy.
    bool shared = false;
    ExtraKeys extra;
};

enum class UIElementType : uint8_t { Image = 0, Box = 1, Text = 2, Progress = 3, Line = 4, Triangle = 5 };

// A UI element's Blend. The splashpack stores its value in bits 1-3 of the
// element flags byte (psxsplash src/ui/uiblend.hh). The export sets STP on the
// drawn texels or CLUT entries of a blended image and on the palette of a
// grey font a blended text uses; psxsplash sets it on a binary font's white.
// Text in the system font always draws opaque (psyqo's chainprintf).
using UIBlend = Blend;
// Where a Text element's text sits between the left and right of its rect.
// psxsplash measures it when it draws, so UI.SetText keeps it. The splashpack
// stores its value.
enum class UITextAlign : uint8_t { Left = 0, Centre = 1, Right = 2 };
struct UICanvas;
struct UIElement;
// Whether element `e` of `canvas` draws with its blend: every one but Text in
// the system font (see effectiveFont).
bool blendable(const UICanvas& canvas, const UIElement& e);

// One UI element. Layout is in screen pixels. Each axis is anchored to a
// fraction of the screen: with anchorMin == anchorMax on an axis, rect x/y is
// the offset of the top-left corner from that point and w/h the size; with
// them apart, the element stretches between the two points and x/y and w/h
// are the insets (left/top, and right minus left / bottom minus top).
struct UIElement {
    UIElementType type = UIElementType::Box;
    std::string name;
    bool visible = true;
    std::array<int, 4> rect{0, 0, 16, 16};  // x, y, w, h
    std::array<float, 2> anchorMin{0, 0}, anchorMax{0, 0};
    std::array<float, 3> color{1, 1, 1};
    // Every type but system-font Text (see UIBlend, blendable); kept but not
    // exported on that one.
    UIBlend blend = UIBlend::Opaque;
    // Text
    std::string text;
    std::string font;  // UIFont name, empty = system font
    UITextAlign align = UITextAlign::Left;
    // A key of the project's string table (strings.json, core/strings.hh):
    // the element shows that key's text in the active language. The export
    // writes the default language's text into the pack; empty = plain text.
    std::string textKey;
    // Line, in screen pixels (anchors and rect do not apply)
    std::array<int, 2> from{0, 0}, to{0, 0};
    // Progress
    std::array<float, 3> background{0.2f, 0.2f, 0.2f};
    int value = 0;  // 0..100
    // Triangle: its points as fractions 0..1 of the rect, so it moves and scales
    // with it, and a colour per point that multiplies the element's: 0.5 (128)
    // leaves it as it is, 1 doubles it. Without a texture or sheet it is untextured.
    std::array<std::array<float, 2>, 3> points{{{0.5f, 0}, {1, 1}, {0, 1}}};
    std::array<std::array<float, 3>, 3> vertexColors{{{0.5f, 0.5f, 0.5f}, {0.5f, 0.5f, 0.5f}, {0.5f, 0.5f, 0.5f}}};
    // The texture point under each, as fractions of the texture (of the cell,
    // with a sheet); unset = the points themselves, the texture laid over the rect.
    std::optional<std::array<std::array<float, 2>, 3>> uv;
    // Image and Triangle
    std::string texture;  // project-relative image
    BitDepth bitDepth = BitDepth::Bpp8;
    bool cutout = true;
    // Sheet-backed: the name of a scene sprite sheet (empty = a plain image)
    // and the cell of it shown, numbered as the sheet's. The sheet's texture,
    // bit depth and cutout then stand in for texture/bitDepth/cutout, and Lua's
    // UI.SetFrame steps through its cells.
    std::string sheet;
    int cell = 0;
    // Image with a sheet: one of the sheet's animations (empty = none), which
    // plays while the image is shown, from the start or once Lua's UI.PlayAnim
    // says so; until then the image shows `cell`.
    std::string anim;
    bool animAtStart = true;
    // An element of a type this build does not know, as JSON text: kept on
    // save, skipped on export.
    std::string unknown;
    ExtraKeys extra;
};

struct UICanvas {
    std::string name;
    bool visible = true;
    int sortOrder = 0;        // 0 = back, 255 = front
    std::string defaultFont;  // UIFont name, empty = system font
    std::vector<UIElement> elements;
    ExtraKeys extra;
};

// A sprite sheet: one texture cut into a grid of cellW x cellH cells,
// numbered row by row from the top left, and the animations that play runs
// of those cells. The splashpack carries only sheets and animations;
// psxsplash's sprites are made from Lua (Sprite.Create) and refer to them by name.
struct SpriteAnim {
    std::string name = "idle";  // looked up across every sheet, so unique in the scene
    int firstFrame = 0;         // absolute cell index in the sheet
    int frameCount = 1;
    int frameDuration = 6;  // vsyncs (1/60 s) each cell shows
    bool loop = true;
    ExtraKeys extra;
    bool operator==(const SpriteAnim&) const = default;
};

struct SpriteSheet {
    std::string name;
    std::string texture;  // project-relative image
    BitDepth bitDepth = BitDepth::Bpp4;
    int cellW = 16, cellH = 16;
    // STP on every drawn texel (16 bpp) or CLUT colour (4/8 bpp), so a
    // blended UI.DrawTexturedTriangle blends it; opaque drawing is unchanged.
    bool semiTransparent = false;
    std::vector<SpriteAnim> anims;
    ExtraKeys extra;
    bool operator==(const SpriteSheet&) const = default;
};

// A tilemap brush: what a painted cell draws and how the world behaves there.
// Cells store brush indices, so changing a brush changes every cell painted with it.
struct TileBrush {
    std::string name = "floor";
    int cell = 0;                         // tileset cell drawn, row by row from 0; -1 draws nothing (a hole)
    bool walkable = true;                 // off: a wall
    int kind = 0;                         // 0: a plain tile; else an object Lua finds with Tile.ObjectAt
    int id = -1;                          // the object's id; -1 numbers each kind 1, 2, 3 in reading order
    std::array<float, 3> color{1, 1, 1};  // the painter's tint, not exported
    ExtraKeys extra;
    bool operator==(const TileBrush&) const = default;
};

// The scene's one screen-space tilemap (psxsplash's TileSystem): a grid of
// brush indices drawn from a sprite sheet's cells, the sheet's cell size being
// the tile size.
struct Tilemap {
    static constexpr int kMaxSide = 256;
    std::string tileset;          // a scene sprite sheet's name
    int width = 32, height = 32;  // 1..kMaxSide
    std::vector<TileBrush> brushes;
    std::vector<std::string> kindNames{"(none)"};                    // labels for kind values, authoring only
    std::vector<int> cells = std::vector<int>(size_t(32 * 32), -1);  // row-major brush indices, -1 = empty
    ExtraKeys extra;
    bool operator==(const Tilemap&) const = default;
    // The brush index at x, y; -1 off the map (or past a short cell list).
    int at(int x, int y) const {
        const size_t i = size_t(y * width + x);
        return x < 0 || y < 0 || x >= width || y >= height || i >= cells.size() ? -1 : cells[i];
    }
    // A new size (each side clamped to 1..kMaxSide), keeping the cells both sizes share.
    void resize(int w, int h);
};

// The font a text element draws with: its own when it names one, else its
// canvas's default font; empty means the system font.
const std::string& effectiveFont(const UICanvas& canvas, const UIElement& e);

// Whether `e` is of a type that takes a texture or a sheet's cell (Image, Triangle).
bool takesTexture(const UIElement& e);

// ---- Triangle elements, with the arithmetic of psxsplash's src/ui/uitriangle.hh.
// A fraction 0..1 as the 4.12 the export writes.
int uiFraction12(float f);
// Where the points of `e` land when its rect is x, y, w, h.
std::array<std::array<int, 2>, 3> uiTrianglePoints(const UIElement& e, int x, int y, int w, int h);
// A point's colour channel as drawn: the element's times the point's / 128.
inline uint8_t uiVertexColor(uint8_t element, uint8_t vertex) {
    return uint8_t(std::min(255, (int(element) * vertex) >> 7));
}
// A colour channel 0..1 as the byte the export writes.
uint8_t uiColorByte(float c);
// The texel under each point, from the corner of a texture (or cell) texW x
// texH texels, never past the last one. `end` marks a coordinate at the
// texture's far edge, which is drawn one further where that is safe.
struct UiTexels {
    std::array<std::array<int, 2>, 3> at{};
    std::array<std::array<bool, 2>, 3> end{};
};
UiTexels uiTriangleTexels(const UIElement& e, int texW, int texH);
// Those the engine draws with when the rect is w x h pixels: one past the last
// texel at the far edge, so every texel shows, unless a pixel of the triangle
// would then sample past the texture; the last texel in that case, per axis.
// Not modelled: an atlas UV of 255 keeps the last texel.
std::array<std::array<int, 2>, 3> uiTriangleDrawnTexels(const UIElement& e, int w, int h, int texW, int texH);

// Cutscene track types, numbered as psxsplash's TrackType.
enum class TrackType : uint8_t {
    CameraPosition = 0,
    CameraRotation = 1,
    ObjectPosition = 2,
    ObjectRotation = 3,
    ObjectActive = 4,
    UICanvasVisible = 5,
    UIElementVisible = 6,
    UIProgress = 7,
    UIPosition = 8,
    UIColor = 9,
    CameraH = 10,
    RumbleSmall = 11,
    RumbleLarge = 12,
    ObjectUVOffset = 13,
    LightPosition = 14,
    LightColor = 15,
    LightIntensity = 16,
    LightRadius = 17,
    LightEnabled = 18,
    // Screen effects, cutscenes only, no target.
    ScreenFade = 19,
    ScreenFadeColor = 20,
    Letterbox = 21,
    Shake = 22,
    Trail = 23,
    // Particle emitter commands: targets an emitter by its object's name, as
    // light tracks target a light; the export writes its particle table index.
    // Each key fires once: value[0] the action (ParticleAction), value[1] the
    // count for a burst.
    ParticleEvent = 24,
    // Room visibility commands, no target: each key fires once, as
    // Room.SetVisible(room, visible, force): value[0] the room index (0-based,
    // exported Room objects in flatten order), value[1] visible and value[2]
    // force (above 0.5 = on). One track can drive several rooms.
    RoomVisible = 25,
    // Scene script events, no target: each key fires once and calls the scene
    // script's onTimelineEvent(id, arg): value[0] the event id (one of the
    // scene's timelineEvents), value[1] the arg.
    LuaEvent = 26,
    // Editor only, never in a pack: the exporter bakes it into a Camera or
    // Object Position track (core/path.hh bakeFollowTrack). Its keys hold
    // progress along `path` (0..1) in value[0]; no target = the camera.
    FollowPath = 200
};
inline bool isScreenTrack(TrackType t) { return int(t) >= 19 && int(t) <= 23; }
inline bool isLightTrack(TrackType t) { return int(t) >= 14 && int(t) <= 18; }
// Tracks whose keys are one-shot commands, fired once when playback reaches
// their frame (psxsplash commandkeys.hh): particle, room and Lua event tracks.
inline bool isCommandTrack(TrackType t) { return int(t) >= 24 && int(t) <= 26; }
// What a particle track's key does to its emitter (psxsplash particleevent.hh).
enum class ParticleAction : uint8_t { Stop = 0, Play = 1, Burst = 2, Clear = 3 };
enum class Interp : uint8_t { Linear = 0, Step = 1, EaseIn = 2, EaseOut = 3, EaseInOut = 4 };

// A key. `value` is in the track's own units: world units for positions,
// degrees for rotations, 0/1 for on/off tracks, 0..100 for progress, pixels
// for UI position and UV offset, 0..1 colour, raw projection H, 0..255 rumble;
// light tracks: world units for position and radius, 0..1 colour, the light's
// intensity, 0/1 enabled; screen tracks: fade amount 0..1, fade colour 0..1,
// letterbox bar height and shake amplitude in pixels, trail 0/1; particle
// tracks: the action (0 stop, 1 play, 2 burst, 3 clear) and a burst's count;
// room tracks: the room index, visible 0/1, force 0/1; Lua event tracks: the
// event id and the arg.
struct Keyframe {
    int frame = 0;  // 0..8191
    std::array<float, 3> value{0, 0, 0};
    Interp interp = Interp::Linear;
    ExtraKeys extra;
};

// Tracks that can drive some axes only, or move from the start (psxsplash's
// TrackAxisFlags; object rotation is worked out at export, bakeRotationAxes).
inline bool hasAxes(TrackType t) {
    return t == TrackType::CameraPosition || t == TrackType::CameraRotation || t == TrackType::ObjectPosition ||
           t == TrackType::ObjectRotation;
}

struct CutsceneTrack {
    TrackType type = TrackType::ObjectPosition;
    // Object tracks: object name. UI canvas tracks: canvas name. UI element
    // tracks: "canvas/element". Light tracks: the runtime light's object name.
    // Particle tracks: the emitter's object name.
    // Camera, rumble, room and Lua event tracks: empty. Follow path: the object, or empty for
    // the camera.
    std::string target;
    std::string path;  // follow path tracks only: the path object's name
    // Camera and object position and rotation tracks (hasAxes): the axes the
    // track leaves alone (bit 0 x, 1 y, 2 z), and whether its keys are offsets
    // from where the target is when playback starts.
    uint8_t keepAxes = 0;
    bool relative = false;
    std::vector<Keyframe> keyframes;
    ExtraKeys extra;
};

// An object rotation track with its axes and offsets worked into its keys: the
// engine keeps no angles for an object, so an axis left alone and the start of
// an offset are the rotation the object has in the scene (`start`, degrees as
// keys have them).
CutsceneTrack bakeRotationAxes(CutsceneTrack t, const std::array<float, 3>& start);

struct CutsceneAudioEvent {
    int frame = 0;
    std::string clip;  // an audio component's clipName
    int volume = 100;  // 0..128
    int pan = 64;      // 0..127
    ExtraKeys extra;
};

// Starts one clip of a skinned mesh, as SkinnedAnim.Play would.
struct SkinAnimEvent {
    int frame = 0;
    std::string object;  // an object with a skin component
    std::string clip;    // the name of one of its clips
    bool loop = false;
    ExtraKeys extra;
};

struct Cutscene {
    std::string name;
    int durationFrames = 90;  // at 30 frames per second
    std::vector<CutsceneTrack> tracks;
    std::vector<CutsceneAudioEvent> audioEvents;
    std::vector<SkinAnimEvent> skinEvents;
    ExtraKeys extra;
};

// Played by Animation.Play. Unlike a cutscene, several run at once and they
// have no camera tracks and no audio.
struct Animation {
    std::string name;
    int durationFrames = 90;  // at 30 frames per second
    std::vector<CutsceneTrack> tracks;
    std::vector<SkinAnimEvent> skinEvents;
    ExtraKeys extra;
};

// A named Lua event of the scene: what a Lua event key fires. The key holds
// the id; the export gives scripts the names as TimelineEvents.<name> = id
// (core/timelineevents.hh). Ids are explicit so renaming or removing an event
// leaves the other keys alone.
struct TimelineEvent {
    std::string name;  // a Lua identifier
    int id = 1;        // -32768..32767
    ExtraKeys extra;
};

struct Scene {
    SceneSettings settings;
    std::vector<Object> objects;
    std::vector<UIFont> fonts;
    std::vector<SpriteSheet> spriteSheets;
    std::optional<Tilemap> tilemap;
    std::vector<UICanvas> canvases;
    std::vector<Cutscene> cutscenes;
    std::vector<Animation> animations;
    std::vector<TimelineEvent> timelineEvents;
    ExtraKeys extra;
};

// A flattened object: the tree walked depth-first pre-order, which is the
// canonical index order of everything the splashpack addresses by position.
struct FlatObject {
    const Object* object;
    Vec3 worldPosition;
    Quat worldRotation;
    Vec3 lossyScale;
    Mat34 localToWorld;
    bool activeInHierarchy;  // Unity's meaning: the object's own active flag and every ancestor's are on
};

// A Trigger's or Hit box's shape in world space: the axis-aligned bounds of it
// after the object's transform, which is what the splashpack stores.
inline Vec3 axisScale(const Mat34& m);
inline void shapeWorldBox(const FlatObject& fo, TriggerShape shape, const Vec3& center, const Vec3& size, Vec3* mn,
                          Vec3* mx) {
    if (shape != TriggerShape::Box) {
        // Round shapes ignore the rotation; a sphere takes the largest scale,
        // a cylinder the larger of its two sideways ones.
        const Vec3 c = fo.localToWorld.point(center), s = axisScale(fo.localToWorld);
        const bool sphere = shape == TriggerShape::Sphere;
        const float side = s.x > s.z ? s.x : s.z;
        const float r = size.x * 0.5f * (sphere && s.y > side ? s.y : side);
        const Vec3 half{r, sphere ? r : size.y * 0.5f * s.y, r};
        *mn = c - half;
        *mx = c + half;
        return;
    }
    const Vec3 half = size * 0.5f;
    for (int i = 0; i < 8; i++) {
        const Vec3 c{(i & 1) ? half.x : -half.x, (i & 2) ? half.y : -half.y, (i & 4) ? half.z : -half.z};
        const Vec3 p = fo.localToWorld.point(center + c);
        *mn = i ? vmin(*mn, p) : p;
        *mx = i ? vmax(*mx, p) : p;
    }
}
inline void hitBoxWorldBox(const FlatObject& fo, Vec3* mn, Vec3* mx) {
    const HitBoxComponent& h = *fo.object->hitBox;
    shapeWorldBox(fo, h.shape, h.center, h.size, mn, mx);
}
inline void triggerWorldBox(const FlatObject& fo, Vec3* mn, Vec3* mx) {
    const std::optional<TriggerComponent>& t = fo.object->trigger;
    shapeWorldBox(fo, t ? t->shape : TriggerShape::Box, {}, t ? t->size : Vec3{}, mn, mx);
}

// The scale of a transform along each local axis.
inline Vec3 axisScale(const Mat34& m) {
    const Vec3 o = m.position();
    return {magnitude(m.point({1, 0, 0}) - o), magnitude(m.point({0, 1, 0}) - o), magnitude(m.point({0, 0, 1}) - o)};
}

// An object's Room box in world space: the axis-aligned bounds of the
// 8 corners of offset +- size/2 after the object's transform.
inline void roomWorldBox(const FlatObject& fo, Vec3* mn, Vec3* mx) {
    const Vec3 half = fo.object->room ? fo.object->room->size * 0.5f : Vec3{};
    const Vec3 off = fo.object->room ? fo.object->room->offset : Vec3{};
    for (int i = 0; i < 8; i++) {
        const Vec3 c{(i & 1) ? half.x : -half.x, (i & 2) ? half.y : -half.y, (i & 4) ? half.z : -half.z};
        const Vec3 p = fo.localToWorld.point(off + c);
        *mn = i ? vmin(*mn, p) : p;
        *mx = i ? vmax(*mx, p) : p;
    }
}

// An object's walk-off zone in world space: the axis-aligned bounds of the
// 8 corners of +- size/2 after the object's transform.
inline void walkoffWorldBox(const FlatObject& fo, Vec3* mn, Vec3* mx) {
    const Vec3 half = fo.object->walkoff ? fo.object->walkoff->size * 0.5f : Vec3{};
    for (int i = 0; i < 8; i++) {
        const Vec3 c{(i & 1) ? half.x : -half.x, (i & 2) ? half.y : -half.y, (i & 4) ? half.z : -half.z};
        const Vec3 p = fo.localToWorld.point(c);
        *mn = i ? vmin(*mn, p) : p;
        *mx = i ? vmax(*mx, p) : p;
    }
}

// A Portal's rectangle in world space. normal/right/up are unit vectors
// along the object's local Z/X/Y axes; the half extents honour the
// object's scale along right/up (Unity exports the raw size instead).
struct PortalFrame {
    Vec3 center, normal, right, up;
    float halfW = 0, halfH = 0;
};
inline PortalFrame portalWorldFrame(const FlatObject& fo) {
    PortalFrame f;
    const Mat34& m = fo.localToWorld;
    const Vec3 ax{m.m[0][0], m.m[1][0], m.m[2][0]};
    const Vec3 ay{m.m[0][1], m.m[1][1], m.m[2][1]};
    const Vec3 az{m.m[0][2], m.m[1][2], m.m[2][2]};
    f.center = m.position();
    f.right = normalized(ax);
    f.up = normalized(ay);
    f.normal = normalized(az);
    const float w = fo.object->portal ? fo.object->portal->width : 0.f;
    const float h = fo.object->portal ? fo.object->portal->height : 0.f;
    f.halfW = w * 0.5f * magnitude(ax);
    f.halfH = h * 0.5f * magnitude(ay);
    return f;
}

// Material mat's texture index as the exporter numbers them: the object's
// distinct textures in material order, a repeated image at the same depth
// keeping its first number. -1 when the material has no texture or does not exist.
int uvTextureSlot(const MeshComponent& mc, size_t mat);
// The materials whose triangles a UV offset track scrolls: the exporter flags a
// triangle when its texture index equals uvOffsetMaterial.
std::vector<size_t> uvOffsetMaterials(const MeshComponent& mc, int index);

// MeshComponent::paint as the scene file holds it: six lowercase hex digits
// (rrggbb) per vertex, no separators, so a painted mesh is one string next
// to its other keys. decodeVertexPaint reads either case and returns nullopt
// for text that is not whole rrggbb groups.
std::string encodeVertexPaint(const std::vector<std::array<uint8_t, 3>>& paint);
std::optional<std::vector<std::array<uint8_t, 3>>> decodeVertexPaint(const std::string& text);

std::vector<FlatObject> flatten(const Scene& scene);

Scene loadScene(const std::filesystem::path& file);
void saveScene(const Scene& scene, const std::filesystem::path& file);

// A prefab file (<name>.prefab): one object tree, written by the scene's
// own object writer, that scenes place as instances (Object::prefab).
// {"format": "splashedit-ng/prefab", "version": 1, "root": {...}}
constexpr int kPrefabVersion = 1;
struct Prefab {
    Object root;
    ExtraKeys extra;  // unknown top-level keys, kept on save
};
Prefab loadPrefab(const std::filesystem::path& file);
void savePrefab(const Prefab& prefab, const std::filesystem::path& file);
// The same as text; readPrefabText throws on anything that is not a prefab
// (`where` names it in the message).
std::string writePrefabText(const Prefab& prefab);
Prefab readPrefabText(const std::string& text, const std::string& where = "prefab");

// Fills every prefab instance of the scene in from its file (relative to
// `projectRoot`): the instance keeps its name, active flags, transform and
// unknown keys, and takes the prefab root's components and children, with
// nested instances in them filled in the same way. Agent waypoints, which
// are world positions, move with the instance: from where the prefab's root
// sits in its file to where the instance sits in the scene. Run again, it
// reloads the files. Returns one message per instance it could not fill (a
// missing or unreadable file, a prefab that includes itself), naming the
// instance by its path of names; such an instance is left without content
// and with prefabResolved false.
std::vector<std::string> resolvePrefabs(Scene& scene, const std::filesystem::path& projectRoot);
// Warnings for names that prefab instances make ambiguous: an object name
// that a Portal (as a room), a cutscene or animation track, or the
// navigation spawnAnchor refers to, carried by more than one object where
// at least one of them comes from a prefab instance's content.
std::vector<std::string> prefabNameWarnings(const Scene& scene);

// Objects with their children as a self-contained JSON document, in the same
// form the scene file stores them: {"splashedit-objects": 1, "objects": [...]}.
// Asset paths stay project-relative strings. For the editor's clipboard.
std::string writeObjectsText(const std::vector<Object>& objects);
// The objects in such a document; nullopt for anything else (plain text,
// other JSON, a later version, an empty list, a malformed object).
std::optional<std::vector<Object>> readObjectsText(const std::string& text);

// UI elements as a self-contained JSON document, the way the scene file
// stores them: {"splashedit-ui-elements": 1, "elements": [...]}. A marker of
// its own, so object and UI element clipboard text never pass for each other.
std::string writeUIElementsText(const std::vector<UIElement>& elements);
// The elements in such a document; nullopt for anything else (object
// clipboard text included), a later version, an empty list or a malformed element.
std::optional<std::vector<UIElement>> readUIElementsText(const std::string& text);

// Skeleton in mesh space. Joint transforms are local to the parent joint
// (parent -1 = mesh space) and give the rest pose.
struct Joint {
    std::string name;
    int parent = -1;
    Vec3 position;
    Quat rotation;
    Vec3 scale{1, 1, 1};
};

struct MeshSkin {
    std::vector<Joint> joints;
    // Per joint, mesh space -> joint space at bind time, 3x4 row-major.
    // Empty = the inverse of each joint's rest transform.
    std::vector<std::array<float, 12>> inverseBind;
    // Per vertex, up to four influences; unused slots have weight 0.
    std::vector<std::array<int, 4>> vertexJoints;
    std::vector<std::array<float, 4>> vertexWeights;
};

struct Mesh {
    std::vector<Vec3> positions;
    std::vector<Vec3> normals;
    std::vector<Vec2> uv;
    std::vector<std::array<float, 4>> colors;
    std::vector<std::vector<int>> submeshes;
    std::optional<MeshSkin> skin;
    // Mesh.bounds as Unity computes it from the vertices.
    Bounds bounds() const;
};

Mesh loadMesh(const std::filesystem::path& file);
void saveMesh(const Mesh& mesh, const std::filesystem::path& file);

// Skeletal animation clip (*.anim): keyframed joint channels, by joint name.
enum class AnimProperty { Position, Rotation, Scale };
enum class AnimInterp { Linear, Step };

struct AnimChannel {
    std::string joint;
    AnimProperty property = AnimProperty::Rotation;
    AnimInterp interp = AnimInterp::Linear;
    std::vector<float> times;   // seconds, ascending
    std::vector<float> values;  // 3 per key (position, scale) or 4 (rotation x,y,z,w)
};

struct AnimClip {
    std::string name;
    float length = 0;  // seconds
    bool loop = false;
    std::vector<AnimChannel> channels;
};

AnimClip loadAnim(const std::filesystem::path& file);
void saveAnim(const AnimClip& clip, const std::filesystem::path& file);
// The loop flag an imported clip starts with, from its name: true when a
// word of it (split at non-letters and lower-to-upper case changes, any case)
// starts with idle, walk, run, jog, loop, cycle, patrol, swim, fly, breath or
// hover, so "Walk", "IdleLong", "walk_cycle" and "Running" loop and "Attack",
// "Death" and "Prune" play once.
bool defaultClipLoop(const std::string& name);

}  // namespace splash
