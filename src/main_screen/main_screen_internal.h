#pragma once

#include "main_screen/main_screen.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <iterator>
#include <cctype>
#include <cfloat>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <functional>
#include <future>
#include <map>
#include <mutex>
#include <optional>
#include <random>
#include <set>
#include <string>

#include "audio.hh"
#include "blocks.hh"
#include "budget.hh"
#include "disc.hh"
#include "licencesim.hh"
#include "licencetmd.hh"
#include "rooms.hh"
#include "splashpack.hh"
#include "particles.hh"
#include "path.hh"
#include "shadow.hh"
#include "import.hh"
#include "editor/asset_fields.hh"
#include "editor/catalog.hh"
#include "editor/document.hh"
#include "editor/file_cache.hh"
#include "editor/mesh_bounds.hh"
#include "editor/gizmo.hh"
#include "editor/player_view.hh"
#include "editor/lua_editor.hh"
#include "editor/memcard.hh"
#include "editor/pivot.hh"
#include "editor/skin_clips.hh"
#include "editor/sprites.hh"
#include "editor/strings_edit.hh"
#include "editor/tilemap.hh"
#include "editor/texture_preview.hh"
#include "terrain.hh"
#include "texture.hh"
#include "webexport.hh"
#include <SDL3/SDL.h>
#include <SDL3/SDL_dialog.h>

#include "gl.h"
#include "ui/brand.h"
#include "ui/colour_hex.hh"
#include "ui/file_dialog.h"
#include "ui/icons.h"
#include "ui/list_reorder.hh"
#include "ui/list_scroll.hh"
#include "ui/popup_place.hh"
#include "ui/scrub.hh"
#include "ui/texture_image.h"
#include "ui/widgets.h"
#include "viewport/ps1view.h"
// The implementation comes from splashcore (core/stb_impl.cpp).
#include <stb_image_write.h>
#include "decal.hh"

using namespace theme;
using namespace ui;

namespace mainscreen {

// Lucide arrow-left (e048), which the shared icon list does not carry.
constexpr const char* kArrowLeft = "\xee\x81\x88";

namespace kind {
constexpr ImU32 mesh = rgb(0x7aa7ff);
constexpr ImU32 light = rgb(0xf2c25c);
constexpr ImU32 camera = rgb(0xb49dff);
constexpr ImU32 audio = rgb(0x46c98a);
constexpr ImU32 script = rgb(0x5ccfe0);
constexpr ImU32 folder = rgb(0x8a91a1);
constexpr ImU32 player = rgb(0xff8fb1);
constexpr ImU32 collider = rgb(0x46c98a);
constexpr ImU32 nav = rgb(0x9fd36b);
constexpr ImU32 trigger = rgb(0xe08cff);
constexpr ImU32 hitBox = rgb(0xff7a6b);
constexpr ImU32 interact = rgb(0xffb86b);
constexpr ImU32 room = rgb(0x40e0d0);
constexpr ImU32 portal = rgb(0xffe14d);
constexpr ImU32 walkoff = rgb(0xff6a00);
constexpr ImU32 agent = rgb(0xff5fa0);
constexpr ImU32 terrain = rgb(0x8fbf5a);
constexpr ImU32 path = rgb(0xc8f06a);
constexpr ImU32 particles = rgb(0xffa45c);
constexpr ImU32 decal = rgb(0xe05050);
constexpr ImU32 hearing = rgb(0x6ad8ff);
constexpr ImU32 prefab = rgb(0x6ab0ff);  // a prefab instance, and .prefab files in the Project panel
}  // namespace kind

void panel(ImDrawList* dl, ImRect r);

float panelHeader(ImDrawList* dl, ImRect r, const char* title, const char* count);

std::filesystem::path playDir();

void releaseMouse(State::Play& p);

void stopPlay(State::Play& p);

Emulator& consoleEmu(State::Play& p, int i);

const GameView& consoleGame(const State::Play& p, int i);

bool canCaptureFrame(const State& st);

void captureFrame(State& st);

void pollFrameCapture(State& st);

bool canPause(const State& st);

void setPaused(State& st, bool paused);

void checkPause(State& st);

void saveGameScreenshot(State& st, const editor::Document& doc);

editor::ObjectPath pickTarget(const editor::Document& doc, const editor::ObjectPath& path);

void renameFromUi(editor::Document& doc, const editor::ObjectPath& path, const std::string& typed);

std::filesystem::path openSceneFile(const editor::Document& doc);

splash::ExportResult exportBuild(const std::vector<std::filesystem::path>& files, const std::filesystem::path& open,
                                        const splash::Scene& scene, const std::filesystem::path& root,
                                        const std::filesystem::path& dir, const std::filesystem::path& reporter = {});

State::Play::Launch launchOf(const std::vector<std::filesystem::path>& files, const std::filesystem::path& open);

void reportBuild(State& st, const char* what, const State::Play::Launch& l, const splash::ExportResult& r);

void togglePlay(State& st, const editor::Document& doc);
// Build > Performance Map (play/perf_map.cpp): Play with psxsplash-profiler
// and perfmap.pos; the lines it prints paint the Scene view (perfMapOverlay).
void startPerfMap(State& st, const editor::Document& doc);
editor::PlayTools perfMapTools(editor::PlayTools eff);
// At the build's end: writes perfmap.pos; false (p.message says why) when the map cannot run.
bool beginPerfMap(State& st, const editor::Document& doc, const splash::ExportResult& r, const editor::PlayTools& eff);
void perfMapLine(State& st);      // after each perf line console 1 printed
void perfMapPlayEnded(State& st); // Play stopped
void perfMapOverlay(ImDrawList* dl, viewport::Ps1View& view, ImVec2 mn, ImVec2 sz, State& st, const editor::Document& doc);

void restartPlay(State& st, const editor::Document& doc);

std::filesystem::path hardwareDir();

void toggleRun(State& st, const editor::Document& doc);

void sendEdits(State& st, const editor::Document& doc);

void simulateLicencePreview(State::Play::LicencePreview& lp, const std::filesystem::path& root, const std::string& licence,
                                   bool noBios);

void startLicencePreview(State& st, const std::filesystem::path& root, const std::string& licence);

void pollLicencePreview(State::Play::LicencePreview& lp);

void updatePlay(State& st, const editor::Document& doc);

extern std::mutex g_pickMutex;

int resizePort(ImGuiInputTextCallbackData* d);

std::string utf8(const std::filesystem::path& p);

std::filesystem::path fromUtf8(const std::string& s);

float buttonWidth(const char* ic, const char* label);

void pushPopupStyle();

// Opens the centred modal `id` (no title bar, not movable) `w` wide, its
// centre at fy of the window's height, in the popup style. True while open.
bool beginModal(const char* id, ImVec2 size, float w, float fy);

void playSetup(State& st, const editor::Document& doc, ImVec2 size);

extern ImRect g_menuRects[7];

extern int g_menuIgnoreClick;

bool projectOut(const State& st);

bool timelineOut(const State& st);

bool viewOut(const State& st);

bool timelineDocked(const State& st);

bool timelineInFront(const State& st);

bool frameInFront(const State& st);

bool consoleTabShown(const State& st);

bool consoleInFront(const State& st);

bool debuggerInFront(const State& st);

bool projectInFront(const State& st);

void setConsoleDocked(State& st, bool on);

void toggleProjectTab(State& st);

float dockTabsWidth(const State& st);

void dockTabs(State& st, ImDrawList* dl, ImRect r);

std::string playersLabel(const editor::PlayTools& t);

ImRect titleBar(State& st, ImDrawList* dl, ImVec2 size, editor::Document& doc);

// Icon and colour for an object, by what it carries.
struct ObjectLook {
    const char* icon;
    ImU32 color;
};

ObjectLook lookOf(editor::ComponentKind k);

ObjectLook lookOf(const splash::Object& o, bool expanded);

bool sceneHasFixedCamera(const std::vector<splash::Object>& objs);

// A Fixed camera bake's image as a GL texture, reloaded when the file is rewritten.
struct BakeThumbView {
    unsigned tex = 0;
    int w = 0, h = 0;
};

BakeThumbView bakeThumb(State& st, const editor::Document& doc, const std::string& file);

void runBake(State& st, editor::Document& doc, viewport::Ps1View& view, const editor::ObjectPath& path);

void lookThroughCamera(editor::Document& doc, viewport::Ps1View& view, const editor::ObjectPath& path);

std::string fileName(const std::string& projectPath);

struct TreeCtx {
    State& st;
    editor::Document& doc;
    ImRect panel;
    float y;
    ImRect list{};  // the visible part of the rows: a row outside it takes no drop
    // The selected object's row, in px from the top of the scrolled rows, when drawn.
    std::optional<float> selTop{};
    float contentTop = 0;  // where the rows' top is drawn this frame (scrolled up past list.Min.y)
    bool selectedHere = false;  // a row was clicked to select it this frame
    bool renameShown = false;
    std::string filter{};  // lower case; empty = every object
    int shown = 0;       // object rows drawn
    // Where a dragged row would land: as child `dropIndex` of `dropParent`,
    // shown as a box around a row (into it) or a line between rows.
    bool hasDrop = false;
    editor::ObjectPath dropParent{};
    int dropIndex = 0;
    bool dropInto = false;
    ImRect dropMark{};
    // Every object row in the order drawn (collapsed and filtered rows left
    // out): what a Shift+click selects a range of (#263).
    std::vector<editor::ObjectPath> order{};
    // A Shift+click this frame, resolved once every row is in `order`.
    std::optional<editor::ObjectPath> rangeTo{};
};

std::string lower(std::string s);

// Dragging a row of a flat list to reorder it (Build scenes, disc tracks,
// patrol and path points, the Strings window), as rows move in the Scene
// panel: pressing a row's grip and moving starts it, a line shows the gap it
// would land in, releasing there moves it, and Escape or a release off the
// list leaves it. A press that does not move is left to the row's widgets.
// One list drags at a time; the drag holds ImGui's active item, so hovers
// and Escape-to-close wait for it.
struct RowDragState {
    ImGuiID list = 0;
    int pressed = -1;  // pressed, not moved past the threshold yet
    bool dragging = false;
    int from = -1;
    std::string label;
    int frame = -1;  // the last frame the list was drawn
};

RowDragState& rowDragState();

extern int g_rowDragEscaped;

bool rowDragging();

class RowDrag {
public:
    // `count` rows; `clip` is the list's visible part (a row outside it takes
    // no press or drop), by default the window's clip rectangle as it is now.
    // Disabled, it neither starts nor takes a drag.
    RowDrag(const char* id, int count, bool enabled = true, std::optional<ImRect> clip = std::nullopt)
        : m_id(ImGui::GetID(id)), m_count(count), m_enabled(enabled),
          m_clip(clip ? *clip : ImRect(ImGui::GetWindowDrawList()->GetClipRectMin(), ImGui::GetWindowDrawList()->GetClipRectMax())) {
        RowDragState& s = rowDragState();
        // A list that was not drawn last frame (closed, scrolled away) lets go.
        if (s.list == m_id && s.frame < ImGui::GetFrameCount() - 1) reset();
    }
    // Row `index` of the list, drawn at `r`; a press in `grip` may drag it.
    void row(int index, ImRect r, ImRect grip, const std::string& label) {
        RowDragState& s = rowDragState();
        ImRect shown = r;
        shown.ClipWith(m_clip);
        grip.ClipWith(m_clip);
        if (!m_enabled || shown.GetWidth() <= 0 || shown.GetHeight() <= 0) return;
        const ImVec2 m = ImGui::GetIO().MousePos;
        if (!s.dragging && ImGui::IsMouseClicked(ImGuiMouseButton_Left) && grip.Contains(m) && !ImGui::GetIO().WantTextInput &&
            ImGui::IsWindowHovered(ImGuiHoveredFlags_AllowWhenBlockedByActiveItem)) {
            s.list = m_id;
            s.pressed = index;
            s.label = label;
        }
        if (!s.dragging || s.list != m_id || !shown.Contains(m)) return;
        // The upper half drops before it, the lower half after it.
        const bool before = m.y < r.GetCenter().y;
        const int slot = before ? index : index + 1;
        m_hasDrop = ui::dropIndex(s.from, slot, m_count) >= 0;
        m_slot = slot;
        const float y = before ? r.Min.y : r.Max.y;
        m_mark = ImRect(ImVec2(r.Min.x, y - 1), ImVec2(r.Max.x, y + 1));
    }
    // After the rows: the gap line and the label at the pointer. The move a
    // release made this frame, {from, to} with `to` the row's new index.
    std::optional<std::pair<int, int>> end(ImDrawList* dl) {
        RowDragState& s = rowDragState();
        if (s.list != m_id) return std::nullopt;
        s.frame = ImGui::GetFrameCount();
        if (s.pressed >= 0 && !s.dragging) {
            if (!ImGui::IsMouseDown(ImGuiMouseButton_Left) || !m_enabled || s.pressed >= m_count) {
                s.pressed = -1;
            } else if (ImGui::IsMouseDragging(ImGuiMouseButton_Left, 6)) {
                s.dragging = true;
                s.from = s.pressed;
                s.pressed = -1;
                ImGui::SetActiveID(m_id, ImGui::GetCurrentWindow());
            }
            return std::nullopt;
        }
        if (!s.dragging) return std::nullopt;
        if (ImGui::GetActiveID() == m_id) ImGui::KeepAliveID(m_id);
        if (m_hasDrop) {
            dl->PushClipRect(m_clip.Min, m_clip.Max, true);
            dl->AddRectFilled(m_mark.Min, m_mark.Max, color::accent, 1);
            dl->PopClipRect();
        }
        // The dragged row's label follows the pointer.
        ImDrawList* fg = ImGui::GetForegroundDrawList();
        const ImVec2 at = ImGui::GetIO().MousePos + ImVec2(14, 4);
        const ImVec2 ts = measure(fonts().regular, type::body, s.label.c_str());
        const ImRect tag(at, at + ts + ImVec2(space::md * 2, space::xs * 2));
        fg->AddRectFilled(tag.Min, tag.Max, color::raised, radius::field);
        fg->AddRect(tag.Min, tag.Max, m_hasDrop ? color::accent : color::borderStrong, radius::field);
        text(fg, tag.Min + ImVec2(space::md, space::xs), fonts().regular, type::body, color::text, s.label.c_str());
        std::optional<std::pair<int, int>> moved;
        if (ImGui::IsKeyPressed(ImGuiKey_Escape, false) || !m_enabled || s.from >= m_count) {
            if (ImGui::IsKeyPressed(ImGuiKey_Escape, false)) g_rowDragEscaped = ImGui::GetFrameCount();
            reset();
        } else if (!ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
            const int to = m_hasDrop ? ui::dropIndex(s.from, m_slot, m_count) : -1;
            if (to >= 0) moved = std::make_pair(s.from, to);
            reset();
        }
        return moved;
    }

private:
    void reset() {
        RowDragState& s = rowDragState();
        if (ImGui::GetActiveID() == s.list && s.dragging) ImGui::ClearActiveID();
        s = RowDragState{};
    }
    ImGuiID m_id;
    int m_count;
    bool m_enabled;
    ImRect m_clip;
    bool m_hasDrop = false;
    int m_slot = -1;
    ImRect m_mark{};
};

bool chevronClicked(ImRect rr, int depth);

void treeObjects(TreeCtx& c, const std::vector<splash::Object>& objs, editor::ObjectPath& path,
                        bool ancestorOff = false);

void placeNewTerrain(const editor::Document& doc, splash::Object& o);

void addObjectPicker(State& st, editor::Document& doc, const viewport::Ps1View& view, ImVec2 pos);

extern std::string g_modelPicked;

extern editor::ObjectPath g_modelTarget;

void SDLCALL onModelPicked(void*, const char* const* files, int);

void notify(State& st, std::string msg, bool bad);

void openScript(State& st, const editor::Document& doc, const std::string& projectPath);

void setUpExternalEditor(State& st, const editor::Document& doc);

void refreshLuaDefinitions(const editor::Document& doc);

std::vector<editor::ObjectPath> commandTargets(const editor::Document& doc, const editor::ObjectPath& path);

void deleteObjects(editor::Document& doc, const editor::ObjectPath& path);

void duplicateObjects(editor::Document& doc, const editor::ObjectPath& path);

void copySelection(State& st, editor::Document& doc, const editor::ObjectPath& path);

void cutSelection(State& st, editor::Document& doc, const editor::ObjectPath& path);

void pasteClipboard(State& st, editor::Document& doc, const std::optional<editor::ObjectPath>& after);

// The other asset fields' file dialogs (texture, scripts, audio, skin clips),
// answered on their own thread and applied next frame to the object they were
// opened for. A file outside the project is copied into it first.
// SceneLua and MemCardIcon: no target object. MemCardIcon replaces icon frame
// `index`, or with index -1 adds the picked files as new frames.
// UiTexture: a UI image's Texture; the target is {canvas, element}.
// UiFont: a Scene fonts Source; `index` is the font.
// SpriteTexture: a sprite sheet's Texture; the sheet is the index.
enum class AssetSlot {
    Texture, Lua, TriggerLua, Clip, SkinClips, SceneLua, MemCardIcon, UiTexture, ClipModels, UiFont, SpriteTexture, ShineTexture,
    DecalTexture
};

void pickAsset(AssetSlot slot, const editor::ObjectPath& target, int index = 0,
                      const std::vector<editor::ObjectPath>& many = {});

void addClipModels(State& st, editor::Document& doc, const editor::ObjectPath& target, const std::vector<std::string>& files);

void applyAssetFiles(State& st, editor::Document& doc, AssetSlot slot, const editor::ObjectPath& target,
                            const std::vector<std::string>& files, bool append = false, int index = -1,
                            const std::vector<editor::ObjectPath>& many = {});

void applyPickedAssets(State& st, editor::Document& doc);

bool slotTakes(int slot, editor::AssetType t, const std::string& path = {});

void slotTarget(State& st, int slot, const editor::ObjectPath& path, ImRect r, ImRect shown, int index = -1,
                       const std::vector<editor::ObjectPath>& many = {});

bool assetAction(State& st, editor::Document& doc, ui::AssetAction a, const char* name, int slot,
                        const editor::ObjectPath& path, int index, const std::vector<editor::ObjectPath>& many = {});

bool slotField(State& st, editor::Document& doc, int slot, const editor::ObjectPath& path, const char* id, const char* name,
                      ImRect r, const char* ic, ImU32 iconColor, const char* shownName, const char* meta, int index = -1,
                      const std::vector<editor::ObjectPath>& many = {});

void newScript(State& st, editor::Document& doc, const editor::ObjectPath* object, editor::ScriptLanguage lang,
                      bool trigger = false, bool addScript = false);

std::optional<editor::ScriptLanguage> newScriptButtons(const char* blocksId, const char* luaId, ImVec2 at, float right,
                                                               const char* blocksTip, const char* luaTip);

bool interactDefined(State& st, const editor::Document& doc, const std::string& lua, bool* exists);

void addInteractEvent(State& st, editor::Document& doc, const std::string& lua);

float centerY(ImFont* font, float size, float y0, float y1);

// File dialogs answer on their own thread; the result is picked up next frame.
enum class FileAsk { None, Open, SaveAs, ExportDisc, ExportPlayer, ExportWeb, OpenProject, ExportWebLink };

extern std::mutex g_fileMutex;

extern FileAsk g_fileAsk;

extern std::string g_filePath;

void SDLCALL onFilePicked(void* kind, const char* const* files, int);

extern const SDL_DialogFileFilter kSceneFilter[];

extern std::mutex g_newProjMutex;

extern std::optional<std::string> g_newProjPicked;

void SDLCALL onNewProjectFolder(void*, const char* const* files, int);

extern const SDL_DialogFileFilter kDiscFilter[];

extern std::mutex g_licenceMutex;

extern std::optional<std::string> g_licencePicked;

void SDLCALL onLicencePicked(void*, const char* const* files, int);

extern const SDL_DialogFileFilter kLicenceFilter[];

extern std::mutex g_playerPickMutex;

extern std::optional<std::pair<int, std::string>> g_playerPicked;

void SDLCALL onPlayerFilePicked(void* which, const char* const* files, int);

extern const SDL_DialogFileFilter kPlayerIconFilter[];

extern const SDL_DialogFileFilter kPlayerConfigFilter[];

extern std::mutex g_licenceTmdMutex;

extern std::optional<std::string> g_licenceTmdPicked;

void SDLCALL onLicenceTmdPicked(void*, const char* const* files, int);

extern const SDL_DialogFileFilter kTmdFilter[];

extern std::mutex g_trackMutex;

extern std::optional<std::string> g_trackPicked;

void SDLCALL onTrackPicked(void*, const char* const* files, int);

extern const SDL_DialogFileFilter kAudioFilter[];

extern std::mutex g_songMutex;

extern std::optional<std::string> g_songPicked;

void SDLCALL onSongPicked(void*, const char* const* files, int);

extern const SDL_DialogFileFilter kSongFilter[];

extern std::mutex g_movieMutex;

extern std::optional<std::string> g_moviePicked;

void SDLCALL onMoviePicked(void*, const char* const* files, int);

extern const SDL_DialogFileFilter kMovieFilter[];

int volumeChar(ImGuiInputTextCallbackData* d);

void startExport(State& st, const editor::Document& doc);

void revealInFolder(const std::filesystem::path& file);

void updateExport(State& st);

std::string playerExportOff(const State& st);

std::string webExportOff(const State& st);

void startPlayerExport(State& st, const editor::Document& doc, bool web = false, bool link = false);

void updatePlayerExport(State& st);

bool openScene(State& st, editor::Document& doc, const std::filesystem::path& file);

bool saveDoc(State& st, editor::Document& doc);

void saveDocAs(editor::Document& doc);

void request(State& st, editor::Document& doc, State::Pending what, const std::filesystem::path& path = {});

void filesPending(State& st, editor::Document& doc);

void unsavedPrompt(State& st, editor::Document& doc, ImVec2 size);

void newProjectModal(State& st, editor::Document& doc, ImVec2 size);

extern std::mutex g_unityPickMutex;

extern std::optional<std::pair<int, std::string>> g_unityPicked;

void SDLCALL onUnityFolder(void* which, const char* const* files, int);

std::string trimmedPath(std::string v);

void newSceneModal(State& st, editor::Document& doc, ImVec2 size);

void unityImportModal(State& st, editor::Document& doc, ImVec2 size);

// ---- Title-bar menus ----

struct MenuEntry {
    enum Kind { Item, Separator, Heading, Submenu } kind = Item;
    std::string label, shortcut;
    std::vector<MenuEntry> sub;  // a Submenu's entries, shown beside it while it is hovered
    bool enabled = true, checked = false;
    std::string tip;  // shown on hover, as why a disabled item is off
    bool choice = false;  // one of a group: the picked one shows a dot, an on/off item a check mark
    std::function<void()> run;
};

MenuEntry item(std::string label, std::string shortcut, bool enabled, std::function<void()> run, bool checked = false);

MenuEntry choice(std::string label, std::string shortcut, std::function<void()> run, bool picked);

MenuEntry separator();

void setPlayers(State& st, int players);

void setPlayInput(State& st, const editor::PlayInput& in);

void setRelay(State& st, bool on);

// The open title-bar menu, under its label.
// A menu popup's flags: drawn by menuRows, which scrolls its rows itself.
constexpr ImGuiWindowFlags kMenuPopupFlags = ImGuiWindowFlags_NoBackground | ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove |
                                             ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoScrollWithMouse;

void menuSize(const std::vector<MenuEntry>& entries, float* outW, float* outH);

std::function<void()> menuRows(const std::vector<MenuEntry>& entries, float w, float h, const std::string& menu = {});

void menus(State& st, editor::Document& doc, viewport::Ps1View& view);

std::optional<editor::ObjectPath> treeRowAt(const State& st, ImVec2 pos);

std::string importNote(const std::vector<std::string>& warnings);

void placeModelFile(State& st, editor::Document& doc, const viewport::Ps1View& view, const std::filesystem::path& src,
                           const ModelTarget& to, editor::StagedModel& staged);

void importPending(State& st, editor::Document& doc, const viewport::Ps1View& view);

void assetDragHint(State& st, ImDrawList* dl, const editor::Document& doc);

void assetRequests(State& st, editor::Document& doc, const viewport::Ps1View& view);

void createPrefabUi(State& st, editor::Document& doc, const editor::ObjectPath& p);

void unpackPrefabUi(State& st, editor::Document& doc, const editor::ObjectPath& p);

void openPrefabUi(State& st, editor::Document& doc, const std::string& file);

bool closePrefabUi(State& st, editor::Document& doc);

bool leavePrefabMode(State& st, editor::Document& doc);

void treeMenu(State& st, editor::Document& doc);

void sceneTree(State& st, ImDrawList* dl, ImRect r, editor::Document& doc, const viewport::Ps1View& view);

void selectionOutline(ImDrawList* dl, viewport::Ps1View& view, ImVec2 mn, ImVec2 sz, viewport::Vec3 a, viewport::Vec3 b,
                             ImU32 col = rgb(0xb3a8ff, 230), float thick = 1.5f);

bool sceneIcon(ImDrawList* dl, viewport::Ps1View& view, ImVec2 mn, ImVec2 sz, viewport::Vec3 p, const char* ic, ImU32 col,
                      const std::string& name = {}, bool picked = false);

void axisWidget(ImDrawList* dl, ImVec2 c, viewport::Ps1View& view);

viewport::Vec3 toGl(splash::Vec3 p);

int bvhShownDepth(const State& st, const splash::ExportStats& s);

int bvhOverlay(ImDrawList* dl, viewport::Ps1View& view, ImVec2 mn, ImVec2 sz, const splash::ExportStats& s, int depth);

float distToSegment(ImVec2 p, ImVec2 a, ImVec2 b);

bool inQuad(ImVec2 p, const ImVec2 q[4]);

splash::Vec3 worldToParentDelta(const splash::Mat34* parentToWorld, splash::Vec3 d);

splash::Vec3 spawnPoint(const viewport::Ps1View& view, const editor::Document& doc,
                               const editor::ObjectPath& parentPath);

float& component(splash::Vec3& v, int i);

bool mouseOnPlaneY(const viewport::Ps1View& view, ImRect r, float y, splash::Vec3* hit);

// Where a gizmo sits: the selected object's projected origin and the world
// length that spans ~76 px on screen at its depth, so every gizmo keeps one
// screen size however far away the object is.
struct GizmoFrame {
    splash::Vec3 wpos;   // object origin, Unity world space
    ImVec2 c;            // its projection
    float len = 0;       // world length of a 76 px arm
    bool visible = false;
};

GizmoFrame gizmoFrame(const viewport::Ps1View& view, ImRect r, const splash::FlatObject& fo);

bool gizmoMayHover(bool active, ImRect r);

// Pieces of viewportPanel (viewport_panel_tools.cpp).
void agentWaypointDrag(State& st, editor::Document& doc, viewport::Ps1View& view, ImRect r, ImVec2 mn, ImVec2 sz,
                       const splash::Object* sel, bool previewing);
void pathPointDrag(State& st, editor::Document& doc, viewport::Ps1View& view, ImRect r, ImVec2 mn, ImVec2 sz,
                   const splash::Object* sel, bool previewing);
void terrainBrushes(State& st, ImDrawList* dl, editor::Document& doc, viewport::Ps1View& view, ImRect r, ImVec2 mn,
                    ImVec2 sz, ImVec2 p, const splash::Object* sel, bool previewing,
                    const std::vector<splash::FlatObject>& flats, int kScene, int kChrome);

float length(ImVec2 v);

void gizmoLabel(ImDrawList* dl, ImRect r, ImVec2 c, ImVec2 at, const char* tag, ImU32 tagCol, const char* value);

// Several objects under one gizmo (#263): the items the drag started from,
// by path, and a parent-space delta for each.
using GizmoItems = std::vector<State::GizmoDrag::Item>;

splash::Vec3 itemDelta(const State::GizmoDrag::Item& it, splash::Vec3 worldDelta);

void editItems(editor::Document& doc, const GizmoItems& items, const std::string& key,
                      const std::function<void(const State::GizmoDrag::Item&, splash::Transform&)>& fn);

void moveGizmo(State& st, ImDrawList* dl, viewport::Ps1View& view, ImRect r, editor::Document& doc, const splash::FlatObject& fo,
                      const splash::Mat34* parentToWorld, const GizmoItems* group = nullptr,
                      const std::function<void(splash::Vec3)>* place = nullptr);

extern const splash::Vec3 kAxis[3];

extern const splash::Vec3 kRingU[3];

extern const splash::Vec3 kRingV[3];

splash::Vec3 eyeUnity(const viewport::Ps1View& view);

void rotateGizmo(State& st, ImDrawList* dl, viewport::Ps1View& view, ImRect r, editor::Document& doc, const splash::FlatObject& fo,
                        const splash::Mat34* parentToWorld, const GizmoItems* group = nullptr);

void scaleGizmo(State& st, ImDrawList* dl, viewport::Ps1View& view, ImRect r, editor::Document& doc, const splash::FlatObject& fo,
                       const GizmoItems* group = nullptr);

const std::optional<splash::Bounds>& localBounds(const editor::Document& doc, const std::string& path);
// Sets the object's Hit box to its mesh's bounds; nothing without a usable mesh.
void fitHitBox(const editor::Document& doc, splash::Object& o);

void selectedBoxGl(const editor::Document& doc, const splash::FlatObject& fo, viewport::Vec3* lo,
                          viewport::Vec3* hi);

void viewportInput(State& st, ImRect r, editor::Document& doc, viewport::Ps1View& view,
                          const std::vector<splash::FlatObject>& flats);

uint16_t hostPad(bool keyboard);

uint16_t keyboardPad(bool keyboard);

std::vector<uint16_t> hostGamepads();

// With linked consoles the Game view holds them all, each with its link
// status line under its picture: 2 side by side when that gives the 4:3
// pictures more room, stacked otherwise; more in a grid of ceil(sqrt(N))
// columns.
static constexpr float kLinkStatusH = 24;

std::vector<ImRect> consoleRects(ImRect r, int n);

// Where a console's frame shows in `pic`: 4:3 like a TV, or integer scaled
// (Game view display bar), cropped to a safe area when asked. `uv0`-`uv1`
// is the part of the texture shown; `whole` is where the whole frame would
// show, so the guides still mark the uncropped frame's safe areas. Also
// tells the console's view whether the frame's lines are tall enough on
// screen for the look's scanlines.
struct GameFrame {
    ImRect rect, whole;
    ImVec2 uv0{0, 0}, uv1{1, 1};
};

// Where the display bar's groups go, in order: Pause and Screenshot, the
// safe-area guides and crop, 4:3 or integer scaling, dithering and wireframe, then the
// look. They fill the tag's row from `x` up to `maxX`; from the first that
// does not fit, a second row from `tagMinX` up to `rowMaxX`; what does not
// fit there either gives way.
struct GameBarFit {
    struct Slot {
        int row = 0;  // 1 or 2; 0: not shown
        float x = 0;
    };
    Slot transport, safe, aspect, look;
    int rows() const { return std::max({1, transport.row, safe.row, aspect.row, look.row}); }
};

static constexpr float kBarIconW = 28;

// The view buttons, right-aligned to `maxX` on the tag's row: the frame
// rate, where the overlay goes and the VRAM window. Saved with Play's tools.
static constexpr float kViewButtonsW = kBarIconW * 3 + space::sm * 2;

// The Game view's overlay (PlayTools::gameOverlay) for one picture in `r`:
// over it, in strips above and below it (`rows` rows of display bar in the
// top one), or over it only while the pointer is on it.
struct GameLayout {
    ImRect pic, top, bottom;
    bool strip = false, shown = true;
    float hintBottom = 0;  // where the keys hint ends, at the bottom
};

void gamePanel(State& st, ImDrawList* dl, ImRect r);

void vramWindow(State& st, ImVec2 size);

ImRect splitViewport(State& st, ImDrawList* dl, ImRect r);

bool samePose(const splash::FlatObject& a, const splash::FlatObject& b, float gte);

void previewCamera(ImDrawList* dl, viewport::Ps1View& view, ImVec2 mn, ImVec2 sz, const editor::Preview& p);

void previewScreen(ImDrawList* dl, ImVec2 mn, ImVec2 sz, const editor::Preview& p);

constexpr ImU32 kNavPortal = rgb(0xff6650);  // nav portal edges, apart from Room portals' yellow

std::string navRoomName(const splash::ExportStats& s, const splash::ExportStats::NavRegionInfo& info, bool scripted);

void pathMarkers(ImDrawList* dl, viewport::Ps1View& view, ImVec2 mn, ImVec2 sz, const splash::FlatObject& fo, int hot);

void agentMarkers(ImDrawList* dl, viewport::Ps1View& view, ImVec2 mn, ImVec2 sz, const splash::AgentComponent& ag, int hot);

// Particle emitters, live: core/particles.hh's simulation (the console's
// integer steps, from the emitter's seed) at 60 ticks a second since the
// emitter last changed, drawn as camera-facing quads of the sheet's cells,
// tinted, farthest first, over the 3D view (nothing hides them). Every
// emitter plays from the start whether or not it autoplays on the console; a
// one-shot one starts again half a second after its last particle dies. One
// with a particle track in the previewed sequence shows that instead, at the
// scrub head: "particle preview: <name> frame F live N".
// Scripted runs print, once per emitter after 120 ticks,
//   particle preview: <name> tick 120 live N drawn D
// and name the emitter's origin vp.particles.<name> and the drawn quads'
// bounds vp.ptbox.<name>.
struct ParticlePreview {
    std::string key;  // what the record and look were made from; a change restarts it
    double start = 0;
    int ticks = 0;
    double idleSince = -1;
    splash::particles::State state;
    bool reported = false;
    // With a particle track: the emitter `posedFrame` frames in, for `posedBy`.
    splash::particles::State posed;
    int posedFrame = -1;
    std::vector<splash::particles::Command> posedBy;
};

void particleOverlay(ImDrawList* dl, viewport::Ps1View& view, ImVec2 mn, ImVec2 sz, const editor::Document& doc,
                            const std::vector<splash::FlatObject>& shown);

struct SceneBlob {
    const splash::Object* object;
    splash::shadow::Blob blob;
};

std::vector<SceneBlob> sceneBlobs(const editor::Document& doc, const std::vector<splash::FlatObject>& shown,
                                         const std::optional<splash::ExportResult>& res);

void shadowReport(viewport::Ps1View& view, ImVec2 mn, ImVec2 sz, const std::vector<SceneBlob>& blobs);

void sceneOverlays(const editor::Document& doc, ImDrawList* dl, viewport::Ps1View& view, ImVec2 mn, ImVec2 sz, const std::vector<splash::FlatObject>& flats,
                          const std::vector<splash::FlatObject>& shown, const splash::Object* sel,
                          const std::optional<splash::ExportResult>& res, State& st);

void paintTool(State& st, ImDrawList* dl, viewport::Ps1View& view, ImRect r, ImVec2 at, editor::Document& doc, int chrome,
                      int scene);

void viewportPanel(State& st, ImDrawList* dl, ImRect r, editor::Document& doc, viewport::Ps1View& view);

std::string fmtFixed(float v);

std::string fmtShort(float v, int decimals = 2);

// A material's palette group as the export builds it, for the mesh inspector:
// the members (splash::paletteGroupMembers, cutout from the texture info) and
// their shared CLUT (splash::paletteGroup, the exporter's), built once per
// member set and again after an asset refresh or in another project.
struct PalGroupInfo {
    std::vector<std::string> members;
    std::vector<uint16_t> palette;  // empty when the members cannot be loaded
    int colours = 0;                // palette entries past the transparent one, without the padding
    int elsewhere = 0;              // textures in the same named group at another depth or cutout
};

PalGroupInfo palGroupInfo(const editor::Document& doc, const std::string& group, splash::BitDepth depth, bool cutout);

uint32_t paletteCrc(const std::vector<uint16_t>& pal);

std::string fmtKB(int bytes);

splash::Vec3 eulerDegrees(splash::Quat q);

splash::Quat quatFromEuler(splash::Vec3 deg);

const char* bppLabel(splash::BitDepth d);

const char* lightingLabel(splash::VertexColorMode m);

const char* colliderLabel(splash::ColliderKind k);
// The Platform switch of a static collider, one object or several.
inline constexpr const char* kPlatformTip =
    "The player can jump onto it and walk off its edges. For raised blocks whose top is wider than twice the player's Radius.";

const char* lightKindLabel(splash::LightKind k);

const std::vector<std::string>& projectImages(const std::filesystem::path& root);

// The scene inspector's Sprite sheets section: the sheets (textures cut into
// cells), the selected sheet's settings and animations, and a preview playing
// the selected animation from the converted texture at psxsplash's timing.
// Every edit is one undo step (editor/sprites.hh).
// Under a direction set's dial and in its tooltip: what the names mean on
// psxsplash (measured: at yaw 0 an object faces the way the default camera looks).
static constexpr const char* kFacingHint =
    "n: back to the camera, s: facing it; pass the object's yaw minus Camera.GetRotation().y";

// The files the Project settings tab offers: the project's scenes, audio
// files, movies and songs, from one walk of its folder. The first walk for a
// project is made at once; after that the folder is walked again every
// second off the frame, and the lists are swapped in when it is done: three
// walks of a big project folder on the frame stalled the editor every second,
// and with it the pad input Play gets (#369).
struct ProjectFileLists {
    std::vector<std::filesystem::path> scenes;
    std::vector<std::string> audio, movies, songs;  // project-relative, '/' separators
};

const ProjectFileLists& projectFileLists(const std::filesystem::path& root, double now);

void projectSettings(State& st, ImDrawList* dl, ImRect r, float y, editor::Document& doc);

int reverbCombo(const char* id, ImRect r, int current, const char* zeroLabel);

std::string reverbTip(const char* lead);

const char* reverbKey(int id);

// Closes a settings card section() opened at `top`: a folded one pops the
// empty clip rect its body ran under and puts y back under the header; an
// open one gets its outline and the gap below it.
void endSectionCard(ImDrawList* dl, bool open, float x0, float x1, float top, float& y);

// A settings panel's body (from `top0` down `r`) taller than the panel: the
// wheel scrolls it and a thin bar at the right edge shows where the view
// sits. `content` is the body's height as measured at the current `scroll`.
void scrollPanelBody(ImDrawList* dl, ImRect r, float top0, float content, float& scroll);

void sceneInspector(State& st, ImDrawList* dl, ImRect r, float y, editor::Document& doc);

// The name and loop flag of the clip file `file`, read again only when its
// time or size changes; nullopt when it does not read.
struct ClipInfo {
    std::string name;
    bool loop = false;
};

std::optional<ClipInfo> clipInfo(const std::filesystem::path& file);

std::optional<bool> clipLoops(const std::filesystem::path& file);

std::string fitWidth(const std::string& t, float w);

float blobShadowSize(const editor::Document& doc, const splash::Object& o);

void multiInspector(State& st, ImDrawList* dl, ImRect r, float y, editor::Document& doc);

void inspector(State& st, ImDrawList* dl, ImRect r, editor::Document& doc, const viewport::Ps1View& view);

std::string kb(size_t bytes);

std::string mb(size_t bytes);

BlocksView::Context blockContext(const editor::Document& doc);

void scriptLine(const char* tag, const std::string& line);

void outputLog(State& st, const char* who, const std::deque<std::string>& lines, uint64_t total, editor::LogView& v,
                      float linesH = 360);

std::string cutTo(ImFont* font, float size, const std::string& s, float room);

void playOutput(State& st, const editor::Document& doc, bool docked, bool inWindow = false);

// The live inspector's files: called once a frame, reads the last answer and
// stops asking when the inspector no longer shows it.
void pollLive(State& st);

float playStatus(ImDrawList* dl, ImRect bar, float x, float maxX, State& st, const editor::Document& doc);

void consoleMoveButtons(State& st, ImVec2 c, bool docked);

void consoleStack(State& st, const editor::Document& doc, bool inWindow);

void logBuild(State& st, const std::string& what, size_t scenes, const splash::ExportResult& r);

void pollConsoles(State& st);

ImRect consoleDock(State& st, ImRect area);

void consoleTab(State& st, ImDrawList* dl, const editor::Document& doc, float tabsW);

void meterFixPanel(State& st, editor::Document& doc);

void statusBar(ImDrawList* dl, ImVec2 size, const editor::Document& doc, State& st);

void stringsWindow(State& st, editor::Document& doc, ImVec2 size);

void shortcuts(State& st, editor::Document& doc, std::optional<editor::DetachPanel> in = std::nullopt);

void updateImports(State& st, editor::Document& doc, const viewport::Ps1View& view);

void debuggerAction(State& st, const editor::Document& doc, ui::DebuggerPanel::Action a);

}  // namespace mainscreen
