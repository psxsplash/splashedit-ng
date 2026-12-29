// Shared internals of the Unity project import (core/unity_import/*.cpp).
// Not part of the public interface; see unity_import.hh for that.
#pragma once

#include <array>
#include <filesystem>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "import.hh"
#include "texture.hh"
#include "unity_import.hh"

namespace splash::unity {

namespace fs = std::filesystem;

namespace detail {

std::string_view trim(std::string_view s);
std::string readText(const fs::path& p);
fs::path fromUtf8(const std::string& s);
std::string generic(const fs::path& p);
std::string lower(std::string s);
std::string extOf(const std::string& path);

struct V2 {
    float x, y;
};
V2 v2Of(const YNode& n, float x, float y);
int roundEven(float f);

// Unity component class IDs this import names in the report.
const char* builtinClassName(int id);
bool isUiClass(const std::string& c);
// What one SplashEdit class becomes in a report line.
std::string laterWhat(const std::string& c);
std::string safeStem(const std::string& s);

struct UComp {
    int classId = 0;
    std::string cls;  // MonoBehaviour class, or the built-in name
    const YNode* body = nullptr;
};

struct UObj {
    std::string name;
    bool active = true;
    Transform t;
    std::vector<UComp> comps;
    int parent = -1;
    std::vector<int> children;
    long long order = 0;  // appearance in its file, for root order
    // An object of a model placed in the scene: the mesh and materials the
    // model's own MeshFilter/MeshRenderer would give it.
    std::string modelMesh;
    std::vector<Material> modelMats;
    bool modelSkinned = false;        // that mesh is the model's SkinnedMeshRenderer's
    std::string modelGuid;            // the placed model, for its clips
    std::map<int, Ref> matOverrides;  // m_Materials.Array.data[i] overrides
    // The RectTransform (class 224) body: m_AnchorMin/Max, m_AnchoredPosition,
    // m_SizeDelta, m_Pivot. nullptr for a plain Transform.
    const YNode* rect = nullptr;
};

struct ModelAsset {
    ImportedModel model;
    std::string error;
    // internal fileID -> (class, name) from the model's .meta
    std::map<long long, std::pair<int, std::string>> ids;
    bool preserveHierarchy = false;  // the .meta keeps a lone top-level node below the root
    // The .meta's clipAnimations (authored clip settings), in order; empty
    // when Unity makes one clip per take.
    struct Clip {
        long long id = 0;  // internalID, 0 when the .meta has none
        std::string name, take;
        bool loop = false;
        long long firstFrame = 0;
    };
    std::vector<Clip> clipSettings;
};

std::map<long long, std::pair<int, std::string>> metaIds(const fs::path& meta);
void applyProperty(YNode& body, const std::string& path, const YNode& value);

class Importer {
  public:
    Importer(const fs::path& unity, const GuidIndex& index, const fs::path& dest, ImportReport& report,
             bool bakeDetail = false)
        : m_unity(unity), m_index(index), m_dest(dest), m_report(report), m_bakeDetail(bakeDetail) {}

    Scene convert(const fs::path& sceneFile, const std::string& sceneName);
    // PSXData: memory card settings for every scene, VRAM areas for the project.
    void readPsxData();
    const MemCardSettings& memCard() const { return m_memCard; }
    const std::vector<VramSettings::Area>& vramAreas() const { return m_areas; }
    bool hasPsxData() const { return m_psxData; }
    // A CD track's file copied into music/; its project path.
    std::string copyMusic(const fs::path& file) { return copyAsset(file, "music", nullptr); }
    // Project-level notes once every scene is in: CD music played from Lua
    // when no tracks were given.
    void finish(bool cdTracksGiven);

  private:
    struct Unit {
        std::vector<int> roots;
        std::map<long long, int> byFid;  // GameObject and Transform fileIDs -> object
    };

    Unit buildUnit(std::vector<YDoc>& docs, int depth);
    Unit instantiate(const YDoc& instanceDoc, int depth);
    Unit instantiateModel(const Ref& source, const YNode& mods);
    std::vector<YDoc>& keep(std::vector<YDoc> docs) {
        m_docStore.push_back(std::make_unique<std::vector<YDoc>>(std::move(docs)));
        return *m_docStore.back();
    }
    const std::vector<YDoc>& parsedFile(const fs::path& p);

    // Appends what object `idx` becomes to `into`: an Object, or for a
    // PSXCanvas a scene canvas and the 3D objects found under it.
    void convertObject(int idx, const std::string& parentPath, std::vector<Object>& into);
    // The canvas of the PSXCanvas object `idx`, added to the scene; its 3D
    // objects (no RectTransform) go to `hoisted` when given, else are reported.
    void convertCanvas(int idx, const std::string& path, std::vector<Object>* hoisted);
    std::optional<UIElement> elementOf(const UObj& o, const std::string& path, float scaleX, float scaleY,
                                       bool& usesCanvasFont);
    void loadingScreen(const Ref& prefab);
    void tilemapOf(const YNode& renderer, const std::string& path);
    // The scene's name for a PSXFontAsset / PSXSpriteSheet asset, converting it
    // into the scene the first time; empty when it cannot be. `cells`: the
    // sheet's cell count (0 when its texture's size is unknown).
    std::string fontOf(const YNode& ref, const std::string& path);
    std::string sheetOf(const YNode& ref, const std::string& path, int* cells = nullptr);
    const YNode* assetBody(const Ref& r, const std::string& cls);
    bool activeInHierarchy(int idx) const;
    void reportAssetsIn(const YNode& body);
    void sceneSettings(const YNode& exp, SceneSettings& st);
    std::optional<MeshComponent> meshOf(const UObj& o, const UComp* mf, const UComp* mr, const std::string& path);
    // A PSXSkinnedObjectExporter on object `idx`: the mesh of the
    // SkinnedMeshRenderer on it or under it, and the skin playing its clips.
    void skinnedObject(int idx, const UComp& exp, const std::string& path, Object& o);
    std::string clipOf(const Ref& r, const std::string& path);
    bool underSkinned(int idx) const;
    Material materialOf(const Ref& r, const std::string& path);
    std::string copyAsset(const fs::path& src, const std::string& folder, int* counter);
    std::string luaOf(const YNode& ref, const std::string& path, const std::string& field);
    std::string textureOf(const Ref& r, const std::string& path);
    fs::path textureFile(const Ref& r, const std::string& path, bool quiet = false);
    std::string detailOf(const Ref& base, const DetailFiles& maps, const std::string& path);
    ModelAsset* model(const std::string& guid, const std::string& path);
    std::string primitive(long long fileId, const std::string& path);
    void item(ReportItem::Kind k, const std::string& object, const std::string& what) {
        m_report.items.push_back({k, m_scene, object, what});
    }

    fs::path m_unity;
    const GuidIndex& m_index;
    fs::path m_dest;
    ImportReport& m_report;
    bool m_bakeDetail = false;
    std::string m_scene;
    std::vector<UObj> m_objs;
    std::vector<std::unique_ptr<std::vector<YDoc>>> m_docStore;
    std::map<std::string, std::vector<YDoc>> m_parsed;  // file -> docs, parsed once
    std::map<std::string, std::string> m_copied;        // source file -> project path
    std::set<std::string> m_taken;                      // project paths given out
    std::map<std::string, std::string> m_primitives;    // name -> mesh path
    std::map<std::string, std::unique_ptr<ModelAsset>> m_models;
    std::map<std::string, std::string> m_clipFiles;  // "guid:fileID" of a clip -> its .anim
    std::set<std::string> m_sceneAssetsReported;
    std::vector<std::string> m_luaFiles;
    MemCardSettings m_memCard;
    std::vector<VramSettings::Area> m_areas;
    bool m_psxData = false;
    // The scene being converted, and its fonts and sheets by asset path.
    Scene* m_out = nullptr;
    std::map<std::string, std::string> m_fonts, m_sheets;
    std::map<std::string, int> m_sheetCells;
    bool m_tilemapSeen = false;
    Ref m_loading;
};

}  // namespace detail

using namespace detail;

}  // namespace splash::unity
