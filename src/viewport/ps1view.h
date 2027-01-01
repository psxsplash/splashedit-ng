#pragma once

#include <imgui.h>

#include <algorithm>
#include <array>
#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <vector>

#include "background.hh"
#include "editor/pick.hh"
#include "editor/player_view.hh"
#include "editor/timeline.hh"
#include "scene.hh"
#include "skin.hh"
#include "texture.hh"

// Edit-view renderer that approximates what the PS1 draws: low internal
// resolution, 15-bit colour with the GPU's 4x4 dither, affine texture
// mapping, vertex snapping and depth fog. It renders the loaded scene.
namespace editor {
class Document;
}

namespace viewport {

struct Vec3 {
    float x = 0, y = 0, z = 0;
};

struct Mat4 {
    float m[16] = {};
    static Mat4 identity();
    static Mat4 perspective(float fovyRad, float aspect, float zn, float zf);
    static Mat4 ortho(float halfW, float halfH, float zn, float zf);
    static Mat4 lookAt(Vec3 eye, Vec3 target, Vec3 up);
    Mat4 operator*(const Mat4& o) const;
};

class Ps1View {
  public:
    bool init();
    // The scene to draw. The buffer is rebuilt when the document's revision changes.
    void setDocument(const editor::Document& doc) { m_doc = &doc; }
    // The timeline's preview, set every frame: the view draws a copy of the
    // document's scene posed by it (the document is never touched). An empty
    // preview draws the document as it is.
    void setPreview(const editor::Preview& p) {
        // The particles are drawn over the scene: a change there rebuilds nothing.
        m_preview.particles = p.particles;
        m_preview.frame = p.frame;
        if (!(p == m_preview)) m_preview = p, m_previewDirty = true;
    }
    const editor::Preview& preview() const { return m_preview; }
    // How far psxsplash draws, in GTE depth units (the ordering table size of
    // the last export), 0 = not known. With the scene's edge fade on, the view
    // fades the last eighth of it to the background as psxsplash does.
    void setDrawDistance(uint32_t gteDepth) { m_drawDistance = gteDepth; }
    // The scene as drawn by the last render(): the posed copy while a preview
    // is on, else the document's. Null without a document.
    const splash::Scene* drawnScene() const;
    // Rebuilds the drawn scene if the document or the preview changed, so
    // drawnScene() is the one the next render() draws. render() does it too.
    void sync();
    // A blob shadow to draw (GL space): a fan from the centre to eight rim
    // points, subtracting `darkness` (0..1) at the centre and nothing at the
    // rim, depth tested against the scene and fading into its fog.
    struct Blob {
        Vec3 centre;
        Vec3 rim[8];
        float darkness = 0;
    };
    // The blobs the next render() draws, until set again.
    void setBlobs(std::vector<Blob> blobs) { m_blobs = std::move(blobs); }
    // A silhouette shadow to draw (GL space): flat triangles that darken what
    // they cover by `darkness` (0..1), once however many overlap a pixel,
    // those of other silhouettes included.
    struct Silhouette {
        struct Corner {
            Vec3 pos;
            splash::Vec2 uv;
        };
        std::vector<Corner> corners;  // three per triangle
        struct Part {
            unsigned texture;  // light falls through its holes
            size_t count;      // of the corners
        };
        std::vector<Part> parts;  // of the corners, in order
        float darkness = 0;
    };
    void setSilhouettes(std::vector<Silhouette> s) { m_silhouettes = std::move(s); }
    // The drawn triangles in Unity world space, by object (drawnScene()'s
    // flatten order), as of the last sync().
    const editor::PickMesh& drawnTriangles() const { return m_pick; }
    // Their UVs, one per position, and what each range throws a shadow with: its
    // texture, or a white one where the console doesn't see the texture's holes (16 bpp).
    const std::vector<splash::Vec2>& drawnUvs() const { return m_pickUv; }
    const std::vector<unsigned>& drawnShadowTextures() const { return m_pickTexture; }
    // Renders at an internal height of `lines` and returns the colour texture.
    unsigned render(int panelW, int panelH, int lines);
    // The rendered picture enlarged in its panel (the Player view's wheel). The
    // functions below that take the panel go through it, so markers, gizmos and
    // picking follow the picture.
    void setPictureZoom(const editor::PictureZoom& z) { m_zoom = z; }
    // Where the whole picture is for a panel: the panel itself at 100%.
    void picture(ImVec2 panelMin, ImVec2 panelSize, ImVec2* min, ImVec2* size) const;
    // Projects a world point into a screen rect matching the panel. Returns false behind the camera.
    bool project(Vec3 p, ImVec2 panelMin, ImVec2 panelSize, ImVec2* out) const;
    // The ray from the eye through a screen point of the panel (GL space, unit direction).
    void ray(ImVec2 screen, ImVec2 panelMin, ImVec2 panelSize, Vec3* origin, Vec3* dir) const;

    // Camera, in GL space. The pivot is the target the eye looks at.
    // Orbits around the pivot by a mouse delta in pixels (the scene follows the mouse).
    void orbit(float dxPx, float dyPx);
    // Slides eye and pivot so the scene follows the mouse. `panelH` sets the pixel scale.
    void pan(float dxPx, float dyPx, float panelH);
    // Moves the eye towards (positive steps) or away from the pivot.
    void dolly(float steps);
    // Puts the pivot at `center` and backs off until a sphere of `radius` fits.
    void frame(Vec3 center, float radius);
    // Turns the camera about the eye by a mouse delta in pixels; the pivot
    // stays in front of it at the same distance.
    void lookAround(float dxPx, float dyPx);
    // Moves eye and pivot by `move` in camera space (right, up, forward).
    void fly(Vec3 move);
    // Moves eye and pivot by a world offset.
    void translate(Vec3 d);
    // Looks along `forward` (GL space, unit) at the same pivot and distance.
    void lookAlong(Vec3 forward);
    void setOrtho(bool on) { m_ortho = on; }
    bool ortho() const { return m_ortho; }
    // Vertical field of view in radians (kFovY unless the Player view sets
    // the engine's, #356, or a Fixed camera's after Look through until the
    // view is turned, zoomed or framed). Clamped to [0.05, 3.0].
    void setFovY(float radians) { m_fovY = radians < 0.05f ? 0.05f : radians > 3.0f ? 3.0f : radians; }
    float fovY() const { return m_fovY; }
    // World units covered by one panel pixel at `depth` in front of the eye.
    float worldPerPixel(float depth, float panelH) const;
    // Index (in splash::flatten order) of the object whose drawn triangles the
    // ray through a screen point hits first, or nullopt.
    std::optional<int> pick(ImVec2 screen, ImVec2 panelMin, ImVec2 panelSize) const;
    // Where (GL space) that ray first meets drawn triangles, or nullopt.
    std::optional<Vec3> pickPoint(ImVec2 screen, ImVec2 panelMin, ImVec2 panelSize) const;
    // The first surface that ray meets: the point and the hit face's normal,
    // turned towards the eye, both in Unity space, and the object (flatten order).
    struct SurfaceHit {
        splash::Vec3 point, normal;
        int object;
    };
    std::optional<SurfaceHit> pickSurface(ImVec2 screen, ImVec2 panelMin, ImVec2 panelSize) const;
    // What the scene view's decal preview found for a decal object of the
    // drawn scene (core/decal.hh), or null (no decal, or not drawn).
    struct DecalInfo {
        int pieces = 0;
        int triangles = 0;                                          // surface triangles covered
        std::vector<std::pair<std::string, int>> covered;           // object name, triangles
        std::vector<std::pair<std::string, std::string>> excluded;  // object name, why
    };
    const DecalInfo* decalInfo(const splash::Object* o) const {
        auto it = m_decalInfo.find(o);
        return it == m_decalInfo.end() ? nullptr : &it->second;
    }
    // Bounds of the scene's geometry, false when it has none.
    bool sceneBounds(Vec3* lo, Vec3* hi) const;
    // Unit right, up and forward vectors of the camera.
    void basis(Vec3* right, Vec3* up, Vec3* forward) const;
    // The camera's rotation in Unity space, what splash::facedObject turns
    // meshes that face the camera by.
    splash::Quat cameraRotation() const;
    float distance() const;
    // 1 up to a 50-unit orbit, then the orbit distance over 50: scales the far
    // plane and the preview fog so a large world (a streamed one) stays visible.
    float viewScale() const { return std::max(1.0f, distance() / 50.0f); }
    // Where the view is rendered from: the eye, or in orthographic a point
    // backed away along the view so nothing near the pivot is clipped.
    Vec3 eye() const;
    Vec3 pivot() const { return m_target; }
    // The camera as a whole, to put back later (prefab mode keeps the scene's).
    struct Pose {
        Vec3 eye, target;
        bool ortho = false;
        float fovY = kFovY;
    };
    Pose pose() const { return {m_eye, m_target, m_ortho, m_fovY}; }
    void setPose(const Pose& p) { m_eye = p.eye, m_target = p.target, m_ortho = p.ortho, m_fovY = p.fovY; }
    // A Fixed camera's bake: the objects marked in `include` (flatten order)
    // drawn clean from `cam` with psxsplash's projection (centre 160,120,
    // distance H, pixel centres on whole screen coordinates) at 320x240, in
    // the scene's background colour and fog. rgba is top row first; sz is
    // each pixel's GTE depth, < 0 where nothing was drawn. Leaves the view as
    // it was (it rebuilds on its next render). False without a document.
    struct BakeShot {
        std::vector<uint8_t> rgba;
        std::vector<float> sz;
    };
    // Full quality (splash::BakeQuality::Full) replaces rgba with the same
    // view lit per pixel by every light the exporter bakes, with soft shadow
    // maps, rendered kBgSupersample times larger and filtered down; sz stays
    // the 320x240 render's.
    bool bake(const splash::BgCamera& cam, const std::vector<bool>& include, BakeShot* out,
              splash::BakeQuality quality = splash::BakeQuality::Ps1);
    static constexpr float kFovY = 0.95f;
    static constexpr float kOrthoBack = 150.0f;  // orthographic: render eye's distance behind the pivot

    bool clean = false;  // false = PS1 look, true = clean view
    // Meshes show only the side psxsplash draws (its NCLIP cull), so a
    // triangle facing away, or with its normals flipped, is gone here as it
    // is in the game (#386).
    bool cullBack = true;
    bool wireframe = false;  // meshes as their triangles' edges
    // Every object with its own mesh, else with the level of detail for where
    // the view looks from. Nothing goes past MeshComponent::lodHideFrom: what is
    // not drawn cannot be clicked.
    bool fullDetail = false;

    // Textures drawn through their palette sidecar's cycles (editor/palette_edit.hh), for
    // scripted checks: "<path> <bpp>bpp step <s0>,<s1>..." each, empty when none.
    std::vector<std::string> cyclingTextures() const;

  private:
    struct Vertex {
        float px, py, pz;
        float u, v;
        float r, g, b;
        float pw = 1;  // bake: px, py, pz, pw are the clip position itself
    };
    // A run of vertices drawn with one GL texture bound.
    struct Batch {
        unsigned tex;
        int start;
        int count;
        bool decal = false;  // drawn after the rest, pulled towards the eye by a polygon offset
        splash::Blend blend = splash::Blend::Opaque;  // others come last, see drawBlended
    };

    void rebuild();
    // The objects with levels of detail as the last rebuild drew them. Unity space, metres.
    struct LodShown {
        size_t object;        // flatten order
        splash::Vec3 lo, hi;  // its world bounds, from its own mesh
        std::vector<float> from;
        size_t level;  // 0 = its own mesh
    };
    std::vector<LodShown> m_lods;
    size_t lodLevelAt(const LodShown& l) const;
    bool lodsChanged() const;
    std::map<std::string, std::array<float, 3>> m_averages;  // splash::averageColour by texture
    unsigned textureFor(const std::string& projectPath);     // cached; white/fallback on empty/error
    struct SkinBake;
    const SkinBake& skinBake(const splash::FlatObject& fo, const std::string& meshPath, const splash::MeshSkin& skin);
    // A texture whose sidecar has cycles shows the PS1 image (what export converts), re-uploaded
    // when a range steps; 0 for any other texture, which textureFor draws from its source.
    unsigned cyclingTextureFor(const std::string& projectPath, splash::BitDepth depth);
    unsigned cyclingTextureLoad(const std::string& key, const std::string& projectPath, splash::BitDepth depth);
    void tickCycles();
    struct CyclingTex {
        std::string sidecarText;  // the sidecar this was built from
        std::string baseKey;      // what the conversion depends on: image, depth and palette source
        splash::PsxTexture base;  // converted onto that source, before entries and cycles
        std::vector<uint16_t> palette;
        std::vector<splash::ClutCycle> cycles;
        std::vector<uint8_t> indices;  // per texel, rows bottom-up as the GL texture
        std::vector<int> steps;        // uploaded
        unsigned id = 0;
        int w = 0, h = 0;
        bool used = false;  // by the last rebuild
    };
    std::map<std::string, CyclingTex> m_cycling;  // by "<path> <bpp>"
    std::map<std::string, unsigned> m_cycleSeen;  // this rebuild's answers, by the same key

    const editor::Document* m_doc = nullptr;
    uint32_t m_drawDistance = 0;
    const std::vector<bool>* m_include = nullptr;  // bake(): only these objects
    // bake(): the camera; rebuild() then writes clip positions (see bakeClip).
    const splash::BgCamera* m_bakeCam = nullptr;
    splash::BgEngineCamera m_bakeEngine;
    static constexpr float kBakeNear = 0.05f, kBakeFar = 2000.0f;
    void bakeClip(const splash::FlatObject& fo, const splash::Mesh& mesh, const std::vector<int>& tri,
                  Vertex* out) const;
    // A Full bake's per-vertex extras, one per m_verts entry: the Unity world
    // position and lighting normal, the colour the light sum multiplies
    // (mat.color untextured, 1 textured) and whether the exporter lights it
    // (Baked vertex colours) or the vertex colour stands.
    struct BakeAttr {
        float wx = 0, wy = 0, wz = 0;
        float nx = 0, ny = 0, nz = 0;
        float ar = 1, ag = 1, ab = 1;
        float lit = 0;
    };
    bool m_bakeWantAttrs = false;  // bake(): rebuild() fills m_bakeAttrs
    std::vector<BakeAttr> m_bakeAttrs;
    unsigned m_fullProg = 0, m_shadowProg = 0, m_lightProg = 0, m_composeProg = 0;
    bool bakeFull(const splash::BgCamera& cam, BakeShot* out);
    unsigned m_builtRevision = 0;
    editor::Preview m_preview;
    bool m_previewDirty = false;
    std::optional<splash::Scene> m_posed;  // the document's scene with m_preview applied
    bool m_built = false;

    std::vector<Vertex> m_verts;
    std::vector<Batch> m_batches;
    // The meshes that face the camera (splash::facingOf): rebuild() puts them
    // in the buffers as they were placed and turnFacing() turns them there, and
    // in the picking mesh, whenever the camera's rotation is another.
    struct FacingRun {
        splash::FlatObject placed;  // its object is only used within turnFacing, on the same scene
        size_t vert, shine, pick;   // the first of each
        std::vector<splash::Vec3> verts, shineVerts, shineNormals, picks;  // as placed, Unity space
    };
    std::vector<FacingRun> m_facing;
    std::optional<splash::Quat> m_facingFor;  // the camera rotation the buffers show
    void turnFacing();
    std::map<std::string, unsigned> m_texCache;
    std::map<unsigned, std::pair<int, int>> m_texSize;       // by GL id, for the preview's UV offsets (texels)
    editor::PickMesh m_pick;                                 // drawn triangles in Unity world space, by object
    std::vector<splash::Vec2> m_pickUv;                      // one per position
    std::vector<unsigned> m_pickTexture;                     // one per range
    std::map<const splash::Object*, DecalInfo> m_decalInfo;  // by object of drawnScene()
    std::map<std::string, splash::Mesh> m_meshCache;         // by project path, for the current load
    // A skinned object's clips baked as the exporter bakes them, for the
    // preview's skin pose; by object name, rebaked when `key` changes.
    struct SkinBake {
        std::string key;
        bool ok = false;
        std::vector<splash::BakedClip> clips;
        std::vector<std::array<int16_t, 3>> bind;
        std::vector<int> vertexBone;
    };
    std::map<std::string, SkinBake> m_skinCache;
    unsigned m_meshCacheLoad = ~0u;
    unsigned m_meshCacheAssets = 0;
    unsigned m_framedLoad = ~0u;
    bool m_haveSceneBounds = false;
    splash::Bounds m_sceneBounds;  // GL space, geometry only

    unsigned m_prog = 0, m_skyProg = 0, m_vao = 0, m_vbo = 0, m_fbo = 0, m_color = 0, m_depth = 0;
    unsigned m_blobProg = 0, m_blobVao = 0, m_blobVbo = 0;
    std::vector<Blob> m_blobs;
    std::vector<Silhouette> m_silhouettes;
    unsigned m_white = 0, m_fallback = 0;
    size_t m_vboCap = 0;

    // Shine (splash::Shine): the shiny triangles once more, with their
    // render-space normals; every render() turns the normals into reflection
    // UVs for the eye, as psxsplash does with the GTE, and draws them blended
    // over the scene (added, or averaged 50/50).
    struct ShineVert {
        float px, py, pz;
        float nx, ny, nz;
        float grey;  // strength / 2: the shader doubles it, so 0.5 draws the image as it is
    };
    struct ShineBatch {
        unsigned tex;
        bool half;
        bool blended;  // on a semi-transparent material: drawn after it
        int start;
        int count;
    };
    std::vector<ShineVert> m_shineSrc;
    std::vector<ShineBatch> m_shineBatches;
    std::vector<Vertex> m_shineVerts;
    unsigned m_shineVao = 0, m_shineVbo = 0;
    void drawShine(Vec3 right, Vec3 up, bool blended);
    // The semi-transparent triangles, farthest first as the console sorts
    // them, each blended over the picture so far. `fog`: the scene's fog
    // colour, what a half blend fades to; the others fade to nothing.
    void drawBlended(const std::function<float(const Vertex&)>& depth, const float fog[3]);
    // Sets GL and the shader's uAlpha to blend as the GPU's mode does; Opaque turns blending off.
    void setBlend(unsigned program, splash::Blend b);

  public:
    // Shine overlay triangles the last rebuild collected (scripted checks).
    size_t shineTriangles() const { return m_shineSrc.size() / 3; }
    // The objects with levels of detail (flatten order) and the one each is
    // drawn at, 0 its own mesh (scripted checks).
    std::vector<std::pair<size_t, size_t>> lodLevels() const {
        std::vector<std::pair<size_t, size_t>> out;
        for (const LodShown& l : m_lods) out.push_back({l.object, l.level});
        return out;
    }

  private:
    int m_fboW = 0, m_fboH = 0;
    Vec3 m_eye{7.6f, 5.2f, 9.2f}, m_target{-0.9f, 0.9f, -2.0f};
    bool m_ortho = false;
    editor::PictureZoom m_zoom;
    float m_fovY = kFovY;
    Mat4 m_viewProj;
};

}  // namespace viewport
