#pragma once

#include <imgui.h>
#include <imgui_internal.h>

#include <array>
#include <chrono>
#include <deque>
#include <filesystem>
#include <functional>
#include <future>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "blend.hh"
#include "disc.hh"
#include "editor/about_view.hh"
#include "editor/asset_browser_view.hh"
#include "editor/build_features.hh"
#include "editor/debugger_view.hh"
#include "editor/frame_view.hh"
#include "editor/hardware.hh"
#include "editor/licences_view.hh"
#include "editor/linkplay.hh"
#include "editor/live_export.hh"
#include "editor/livestate.hh"
#include "editor/log_view.hh"
#include "editor/lua_editor_view.hh"
#include "editor/luadebug.hh"
#include "editor/meter_fixes.hh"
#include "editor/model_import.hh"
#include "editor/perfmap.hh"
#include "editor/play.hh"
#include "editor/project.hh"
#include "editor/relay.hh"
#include "editor/song_sizes.hh"
#include "editor/terrain_edit.hh"
#include "editor/texture_preview_view.hh"
#include "editor/tilemap_view.hh"
#include "editor/timeline_view.hh"
#include "editor/tree_filter.hh"
#include "editor/ui_canvas_view.hh"
#include "editor/vertex_paint.hh"
#include "emulator.h"
#include "game_view.h"
#include "main_screen/viewport/ui_overlay.hh"
#include "player.hh"
#include "unity_import.hh"
#include "unitymath.hh"
#include "viewport/ps1view.h"

namespace viewport {
class Ps1View;
}
namespace editor {
class Document;
}

namespace mainscreen {

// Where an imported model goes (see editor::ModelTarget).
using ModelTarget = editor::ModelTarget;

// A camera in world units, yaw 0 along +Z, pitch above 0 down, radians.
struct LookFrom {
    splash::Vec3 eye;
    float yaw = 0, pitch = 0;
};

struct State {
    int tool = 1;      // 0 hand, 1 move, 2 rotate, 3 scale, 4 paint (vertex colours)
    int viewMode = 0;  // 0 PS1, 1 clean
    // Prefab mode, one entry a level deep: the camera and look to put back on leaving it.
    struct PrefabView {
        viewport::Ps1View::Pose pose;
        int viewMode = 0;
    };
    std::vector<PrefabView> prefabViews;
    // The scene view's Player view (#356): looking through the player's start
    // camera with the engine's projection H. `playerViewBack` is the camera to
    // put back on leaving it. `projH` is a preview setting, kept per project in
    // the preferences (editor::loadProjectionH), loaded for `projHProject`.
    bool playerView = false;
    std::optional<viewport::Ps1View::Pose> playerViewBack;
    // The finished picture enlarged, in the Player view and with the UI alone;
    // `pictureZoomable` is whether this frame's view takes the wheel for it.
    editor::PictureZoom pictureZoom;
    bool pictureZoomable = false;
    std::optional<LookFrom> lookFrom;  // the Scene view goes there on its next frame
    int projH = 0;                     // the slider's try-out; 0: the scene's own H
    // The scene's H last seen, and in which load of which scene: an edit of it
    // drops the try-out.
    int projHScene = 0;
    unsigned projHSceneLoad = 0;
    std::filesystem::path projHProject;
    bool projHLoaded = false;
    bool framePrefab = false;  // frame the whole prefab once it is drawn
    bool maximized = false;    // set by the main loop each frame; picks the maximize or restore button
    bool quit = false;         // the close button was pressed
    std::string saveError;     // last Ctrl+S failure, shown in the status bar; empty after a good save
    // A file dragged over the window: where the pointer is while it hovers,
    // and files released but not imported yet, each with where it landed.
    struct Drop {
        bool hovering = false;
        ImVec2 pos{-1, -1};
        std::vector<std::pair<std::string, ImVec2>> files;
        // Released on the Scene view out in its own window (#345): where, in
        // that window's coordinates (viewWindowRect's).
        std::vector<std::pair<std::string, ImVec2>> viewFiles;
    } drop;
    // The inspector's Model field this frame (a drop on it replaces that
    // object's model), clipped to the panel; empty when not shown.
    ImRect modelField;
    std::vector<int> modelFieldPath;
    // Scene tree rows drawn this frame (a drop on one adds the model as that
    // object's child), and the viewport panel (a drop there lands where the
    // pointer meets the scene).
    std::vector<std::pair<ImRect, std::vector<int>>> treeRows;
    ImRect viewportRect;
    // The Scene view out in its own window, as it last drew there (in that
    // window's coordinates); empty while it is not out.
    ImRect viewWindowRect;
    // A point in the main window (its UI coordinates) in the Scene view's own
    // window's, through where the two are on the desktop: where a drag out of
    // the Project panel was let go over that window. Set by the shell; empty,
    // or nullopt while that window is not open.
    std::function<std::optional<ImVec2>(ImVec2)> toViewWindow;
    // The Scene tab was in front last frame: picked again while the Scene view
    // is out, its window comes to the front.
    bool sceneTabWas = true;
    // Outcome of the last model import, in the status bar until noticeUntil (ImGui time).
    std::string notice;
    bool noticeBad = false;
    double noticeUntil = 0;
    // A file the notice offers to show in its folder (a written disc image); notify clears it.
    std::filesystem::path noticeReveal;
    // Add object (+ / Ctrl+A) and Add component pickers: open next frame, and the shared search text.
    bool openAddObject = false;
    bool openAddComponent = false;
    std::string pickQuery;
    // The component on the clipboard, read again when the shell sets clipStale.
    bool clipStale = true;
    std::optional<editor::ComponentClip> compClip;
    // A paste that replaces components, waiting for its prompt's answer.
    struct ComponentAsk {
        editor::ComponentClip clip;
        std::vector<editor::ObjectPath> paths;
        bool opened = false;
    };
    std::optional<ComponentAsk> compAsk;
    // Gizmo snapping, to the steps in play.tools.snapSteps. Ctrl snaps while it is off.
    bool snap = true;
    // The inspector's Scale lock (#264; on or off in play.tools.scaleLock):
    // scaleLockFrom is the scale an edit under the lock began from,
    // scaleLockWrote what it last wrote: a scale that no longer matches it
    // starts a new edit.
    std::optional<splash::Vec3> scaleLockFrom;
    splash::Vec3 scaleLockWrote;
    // The same with several objects selected (#263): each object's scale
    // when the edit began, so each keeps its own proportions.
    std::vector<std::pair<std::vector<int>, splash::Vec3>> scaleLockFromMany;
    bool gizmos = true;  // viewport draws trigger boxes, interaction radii and nav regions
    // The Scene view's particle emitters, playing in a loop. Off, only the ones
    // the inspector's Preview buttons started (#525) are drawn, until they are
    // done. particleAsk: a button pressed this frame, for particleOverlay();
    // particlesAsked: the emitters a button has playing.
    bool particles = true;
    enum class ParticleAsk { Play, Stop, Burst };
    std::optional<std::pair<std::string, ParticleAsk>> particleAsk;
    std::set<std::string> particlesAsked;
    // The Scene view's meshes: only the side the console draws (#386), and
    // as edges only.
    bool cullBack = true;
    bool wireframe = false;
    // The viewport draws the exported BVH's boxes down to bvhDepth (-1: every
    // level). Its own toggle, independent of gizmos.
    bool bvhShow = false;
    int bvhDepth = -1;
    // Nav regions from the last export: outlines (navShow), "R<k>" labels at
    // the centroids that select a region when clicked (navLabels), portal edges
    // (navPortals), and the region the Scene inspector details (-1: none).
    bool navShow = true;
    bool navLabels = false;
    bool navPortals = false;
    int navRegion = -1;

    // Build > Performance Map (editor/perfmap.hh): a Play that boots the
    // -profiler engine with perfmap.pos beside the game, so the engine walks
    // the nav mesh and reports render time per pose. `asked`: the next Play
    // build is a map run. `walking`: this Play's lines feed `run`. The
    // finished map (its points, the outlines of the export it was sampled
    // from, the readings) stays until the next run; `show` paints it.
    struct PerfMap {
        bool asked = false;
        bool walking = false;
        editor::PerfMapRun run;
        std::vector<editor::PerfMapPoint> points;
        std::vector<std::vector<splash::Vec3>> outlines;
        float spacing = 0;
        editor::PerfMapResult result;
        bool show = true;
        std::string status;    // the legend's last line: progress, or why it failed
        int reported = -1;     // poses last printed in scripted runs
        unsigned sceneId = 0;  // Document::loadId of the scene it maps
        int yaws = 1;
    } perfMap;

    // Background dry-run export feeding the status bar's budget meters and problem count.
    editor::LiveExport live;
    // The build Play boots, for the meters (LiveExport::setEngine); looked at once a second.
    editor::EngineInfoCache engineInfo;
    editor::SongSizes songSizes;
    editor::BuildFeatures buildFeatures;
    double engineCheckedAt = -1e9;

    // Play (F5): export, then pcsx-redux.
    struct Play {
        std::filesystem::path settingsFile;  // where tools are saved; empty = not saved (screenshot mode)
        // The user's preferences directory (SDL_GetPrefPath), where Play keeps
        // each project's memory cards (editor::cardsDir); a screenshot run's
        // --prefs-dir. Empty: the cards stay in the Play directory.
        std::filesystem::path prefDir;
        editor::PlayTools tools;              // as set by the user; withDefaults() fills the rest
        std::filesystem::path bundleDir;      // where the editor lives; redux/ and engine/ ship there
        std::filesystem::path captureScript;  // assets/framecapture.lua, passed to redux for Capture frame
        // The Disc section's Preview boot screen: the pcsx-redux booting the
        // licence alone (editor::licencePreviewCommand) and since when (SDL
        // ticks); the script it runs (assets/licencepreview.lua); the last
        // frame as a GL texture (0: none) and its size; the licence it was
        // made for (DiscSettings::licence); its scripted status ("" none yet,
        // ok, no-bios, failed:<why>) and the line shown under the button.
        struct LicencePreview {
            Emulator emu;
            uint64_t startedAt = 0;
            std::filesystem::path script;
            unsigned tex = 0;
            int width = 0, height = 0;
            std::string licence, status, message;
            // Simulated (splash::simulateLicence, no BIOS): asked for with the
            // toggle, or used when no BIOS is set; the fonts it draws the text
            // in (assets/fonts); the sectors it last drew (redrawn when they
            // change) and when they were last read (seconds).
            bool simulated = false;
            std::filesystem::path fontDir;
            std::vector<uint8_t> simSectors;
            double simAt = -1;
        } licencePreview;
        bool capturing = false;  // a capture.flag is out, waiting for capture.gpd
        // Pause (the Game view): every console's pause.flag is out
        // (editor::requestPause), since when (SDL ticks), and the vblank
        // count then, to tell a redux that did not pause. vramView: the VRAM
        // window is asked open (vramOpen: open it this frame) and is shown.
        bool paused = false;
        uint64_t pausedAt = 0;
        bool pauseChecked = false;
        bool vramOpen = false, vramShown = false;
        bool screenshot = false;  // Screenshot was clicked; updatePlay saves it
        uint64_t captureAt = 0;   // SDL ticks when it was written
        std::future<splash::ExportResult> build;
        // The session's consoles, cons[0] being console 1 (the only one with
        // 1 player): its pcsx-redux, what it shows once it has published a
        // frame, its last link report, the output lines read so far and its
        // output popup's filter. A fixed array, so references to one stay put.
        struct Console {
            Emulator emu;
            GameView game;
            std::optional<editor::LinkStatus> link;
            uint64_t linesSeen = 0;
            editor::LogView log;
        };
        std::array<Console, editor::kMaxPlayers> cons;
        bool gameFocus = false;  // the Game view has the keyboard (a click in either view moves it)
        // The Game view's own window (#345) has the OS keyboard focus (the shell's).
        bool gameWindowFocused = false;
        // The host mouse as a player's mouse (tools.input): captured by a
        // click in the game, released by Escape or losing focus; in SDL's
        // relative mode except in scripted runs, whose pointer moves come
        // through ImGui. Buttons count once the capturing click is let go.
        // Motion left over from whole counts carries to the next frame.
        bool scripted = false;
        bool mouseCaptured = false, mouseArmed = false, relativeMouse = false;
        float mouseRestX = 0, mouseRestY = 0;
        bool v1Noted = false;          // said once per Play that this redux has no version 2 input
        bool showControllers = false;  // the Game view's Controllers list is open
        // Play with linked consoles (tools.players): the session's console
        // count and whether they go through the relay, fixed when Play
        // starts; the console waiting to start (0: none) and since when (each
        // starts only once the one before it has connected: redux's client
        // tries once, at startup); which console has the keyboard and pad;
        // why a console did not start; and which console a capture in flight
        // asked. Two consoles without the relay link directly on linkPort.
        int players = 1;
        bool relayed = false;
        // Relayed over PCDRV tcp:// (editor::relayWire): every console runs
        // with -pcdrvnet and reaches the relay's raw port instead of SIO1.
        bool pcdrvNet = false;
        int focus = 0;
        uint16_t linkPort = 0;
        int starting = 0;
        uint64_t startSince = 0;
        bool networkId = false;  // the played scene has a Network id
        std::string linkError;
        int captureConsole = 0;
        // The relay (editor/relay.hh) of the last relayed Play, kept after it
        // stops so the Network view still shows what it routed. The Network
        // view: which tab the output popup shows (0 Output, 1 Network), its
        // filter, and while paused, the packets it froze on.
        std::unique_ptr<editor::relay::Relay> relay;
        int outputTab = 0;
        editor::relay::PacketFilter netFilter;
        bool netPaused = false;
        std::vector<editor::relay::Packet> netFrozen;
        float split = 0.5f;      // share of the viewport the Scene view keeps while the game runs
        uint64_t startedAt = 0;  // SDL ticks when redux started, to notice it never publishing
        std::string message;     // why the last Play did not start, for the status bar
        // The last finished Play, Run on hardware or Export build's problems the
        // open scene's live export does not already list (the Problems popup's
        // second part), and, per build in flight, the open scene's tag in it
        // (splash::sceneTag; nullopt when it is not in the build list) and the
        // number of scenes it builds.
        editor::BuildReport built;
        struct Launch {
            std::optional<std::string> openTag;
            size_t scenes = 0;
        } playLaunch, hwLaunch, discLaunch, playerLaunch;
        bool openSetup = false, openOutput = false;
        // The live inspector (editor/livestate.hh, inspector/sections/in_game.cpp):
        // what was asked of which console, its last answer, and a change of the
        // position the game has not shown yet, held until `heldUntil`.
        struct Live {
            std::optional<editor::LiveWant> want;
            uint64_t wantedAt = 0;  // when a section last asked; it stops asking once none does
            int console = 0;
            uint64_t readAt = 0;
            editor::LiveState state;
            editor::LiveMove held;
            editor::LiveChange change;  // not taken by the game yet
            // The object `forObject` was worked out from, and the edit it was at.
            std::optional<editor::ObjectPath> path;
            unsigned revision = 0;
            std::optional<editor::LiveWant> forObject;
            uint64_t heldUntil = 0;
        } live;
        // The Console panel's stack (#416, panels/consoles.cpp): Play's output,
        // Run on hardware's, what each build reported, and command shells.
        // `selected` is a kind below or a terminal's id. The logs drop out of
        // the stack at `hwGone`, `buildGone` lines and come back with the next.
        struct Consoles {
            static constexpr int kPlay = 0, kHardware = 1, kBuild = 2, kTerminals = 3;
            struct Terminal {
                int id = 0;
                Emulator shell;
                editor::LogView log;
                std::string typed;
                std::vector<std::string> history;
                int recalled = 0;    // place in history, its size when not recalling
                bool focus = false;  // the command field takes the keyboard next frame
            };
            std::vector<std::unique_ptr<Terminal>> terminals;
            int selected = kPlay;
            bool typing = false;  // a terminal's command field had the keyboard when last drawn
            std::deque<std::string> build;
            uint64_t buildTotal = 0, buildGone = 0, hwGone = 0;
            editor::LogView buildLog;
            std::map<int, uint64_t> seen;  // lines printed when each was last in front
            bool playWas = false, hwWas = false;
        } consoles;
        // Export (Ctrl+B): a disc image built in the background, where it goes,
        // and whether the setup popup was opened for it rather than for Play.
        std::future<splash::DiscResult> disc;
        std::filesystem::path discOut;
        std::filesystem::path discWritten;  // the last disc image Export wrote, for Show Disc Image in Folder
        // Export Standalone Player: the disc and the player folder built in the
        // background (the player's errors and warnings among the disc's) and
        // the launcher it wrote, and the folder it goes in.
        struct PlayerExport {
            splash::DiscResult disc;
            std::filesystem::path launcher;
        };
        std::future<PlayerExport> player;
        std::filesystem::path playerOut;
        bool playerWeb = false;   // the export running or last run is Export for the Web
        bool playerLink = false;  // ... or Export Web Link (playerWeb too)
        int setupFor = 0;         // which action the setup popup is for: 0 Play, 1 Export, 2 Run on hardware
        // Run on hardware (Ctrl+F5): the export it uploads, then the serial session.
        std::future<splash::ExportResult> hwBuild;
        editor::HardwareRun hw;
        std::string hwPort;               // the port the session was started on
        std::vector<std::string> ports;   // serial ports found when the setup popup opened
        std::filesystem::path exportTo;   // screenshot mode: write here instead of asking
        std::filesystem::path playerTo;   // the same for Export Standalone Player (a folder)
        std::filesystem::path webTo;      // and for Export for the Web
        std::filesystem::path webLinkTo;  // and for Export Web Link
        // What the engine reported using in the last Play of scene `peakScene`
        // (Document::loadId), kept after it stops.
        std::optional<editor::RenderPeak> peak;
        unsigned peakScene = 0;
        // Its triangles lost or bent (editor::RenderLost): the last report,
        // when it came (ImGui time) and how long after the one before, for
        // the Game view while it runs; and the worst per cause, kept like peak.
        std::optional<editor::RenderLost> lost;
        double lostAt = 0, lostGap = 0;
        editor::RenderLost lostMax;
        // The output popup's filter, clear point and wrapping for Run on hardware.
        editor::LogView hwLog;
        // Live edits: the document revision the running game was last sent,
        // the revision seen last frame and since when, the export in flight,
        // the count written to reload.flag, and the open scene's place in the
        // build list Play exported (-1 when it is not in it: no live edits).
        std::future<splash::ExportResult> reload;
        unsigned sentRev = 0, seenRev = 0, reloadGeneration = 0;
        // Lua breakpoints: whether this Play wrote luabp.txt (1 player only:
        // linked consoles share the PCdrv directory), the count written to
        // it, what console 1 reports, and the stop the editor last showed.
        bool debugOn = false;
        bool debugBuilt = false;   // the running build kept line numbers (there were breakpoints)
        bool reloadDebug = false;  // send a live edit now, to rebuild with them
        unsigned bpGeneration = 0;
        editor::DebugSession debug;
        int debugShown = 0;
        int reloadIndex = 0;
        double seenAt = 0;
    } play;

    // F2 rename in the tree: the object's path, and whether the editor still has to open.
    bool renaming = false;
    bool renameStart = false;
    std::vector<int> renamePath;

    // Viewport mouse: which button started the current press, and whether it
    // moved far enough to count as a drag rather than a click.
    int vpButton = -1;
    bool vpDragged = false;
    bool vpAlt = false;  // Alt was down when the press started (orbit / zoom drags)

    // Right-button flythrough: speed (wheel while held), how long a move key
    // has been held (acceleration), and when the speed readout fades.
    float flySpeed = 3.0f;
    float flyHeld = 0;
    double flySpeedShownUntil = 0;

    // Shift+F: the camera keeps the selected object framed as it moves.
    bool follow = false;
    const void* followObject = nullptr;
    float followAt[3] = {};
    // A hierarchy double-click asks the viewport to frame the selection.
    bool frameRequest = false;
    // Object > Align with View, done where the viewport has the camera.
    bool alignRequest = false;

    // Scene panel: the filter and a request to put the caret in it
    // (Ctrl+F); a row being dragged onto a new parent; the context menu to
    // open next frame (1 = the object at treeMenuPath, 2 = the panel's own
    // menu) and where, with treeMenuRight anchoring its right edge there.
    editor::TreeFilter treeFilter;
    bool focusTreeFilter = false;
    bool treeDragging = false;
    std::vector<int> treeDragPath;
    // Every object the drag carries: the pressed row's alone, or, when it is
    // part of a multi-selection, the selection's top-level objects (#263).
    std::vector<std::vector<int>> treeDragPaths;
    int treeMenu = 0;
    int treeMenuShown = 0;
    std::vector<int> treeMenuPath;
    ImVec2 treeMenuPos;
    bool treeMenuRight = false;
    // The Scene panel's rows scroll: how far up (px), the rows' height last
    // frame (to clamp before they are drawn again), the thumb being dragged, and
    // the selection and filter it last brought into view: a selection made
    // anywhere (viewport, a new object, --select) is scrolled to once, the
    // wheel is left alone otherwise.
    float treeScroll = 0;
    float treeContent = 0;
    bool treeThumbHeld = false;
    bool treeRevealPending = false;  // the selection's groups were opened; scroll to its row next frame
    std::optional<std::vector<int>> treeSeenSelection;
    // Where a Shift+click range in the Scene panel starts: the row last
    // clicked plainly or with Ctrl (#263).
    std::optional<std::vector<int>> treeAnchor;
    editor::TreeFilter treeSeenFilter;

    // The title-bar menu that is open (index into File..Help), or -1.
    int menuOpen = -1;
    // Recently opened scenes (File menu), and an action held behind the
    // unsaved-changes prompt until the user saves, discards or cancels.
    editor::RecentScenes recent;
    // Recently opened projects (File > Recent projects): their folders, kept
    // in the user's preferences beside the recent scenes, never in a project.
    editor::RecentScenes recentProjects;
    enum class Pending { None, New, Open, Recent, Quit, ImportUnity, NewScene, OpenProject, RecentProject };
    Pending pending = Pending::None;
    std::filesystem::path pendingPath;  // the scene for Pending::Recent, the folder for Pending::RecentProject
    bool openUnsaved = false;
    bool unsavedShown = false;   // the prompt is up; document shortcuts wait
    bool quitRequested = false;  // window close: asks first when there are changes
    ui::AboutPage about;         // Help > About SplashEdit

    // New Project (Ctrl+N): the modal that picks a template, a name and a
    // folder. templatesDir is the editor's templates/ (main.cpp sets it).
    struct NewProjectDialog {
        std::filesystem::path templatesDir;
        std::vector<editor::TemplateInfo> templates;  // listed when the modal opens
        int selected = 0;
        std::string name, location;
        std::string error;   // why the last Create failed, shown in the modal
        bool open = false;   // open the modal next frame
        bool shown = false;  // the modal is up; document shortcuts wait
    } newProject;

    // File > New Scene: the name of an empty scene added to the open project.
    struct NewSceneDialog {
        std::string name;
        std::string error;   // why the last Create failed
        bool open = false;   // open the modal next frame
        bool shown = false;  // the modal is up; document shortcuts wait
    } newScene;

    // The inspector's tabs: 0 the selection or the scene (per-scene settings),
    // 1 Project settings (the build list, vram.json and disc.json), shown
    // whatever is selected.
    int inspectorTab = 0;

    // File > Import Unity Project...: the scenes of a Unity SplashEdit
    // project made into a new project (splash::unity::importProject), run on
    // a worker thread; then the same modal shows what was not brought over
    // while the new project opens beneath it.
    struct UnityImportDialog {
        std::string source, dest;  // the Unity project folder and the new project's folder, as typed or picked
        struct Row {
            std::string name, path;  // "SCN_Menu", "Assets/Scenes/SCN_Menu.unity"
            bool on = true;          // imported
            bool exporter = true;    // holds a PSXSceneExporter
        };
        std::vector<Row> scenes;  // in the order they are imported (scenes.list)
        // CD music files as typed or picked: [0] is disc track 2. Unity keeps
        // this list in its editor preferences, not in the project.
        std::vector<std::string> cdTracks;
        bool bakeDetail = false;  // normal and occlusion maps baked into textures
        std::string listedFor;    // the source `scenes` was read for
        std::future<splash::unity::ImportReport> running;
        std::filesystem::path runningDest;
        std::optional<splash::unity::ImportReport> result;  // set: the report page
        std::filesystem::path resultDest;
        std::string error;   // why the last import failed, shown in the modal
        bool open = false;   // open the modal next frame
        bool shown = false;  // the modal is up; document shortcuts wait
    } unityImport;
    // View > Strings: the project's string table (editor::projectStrings()).
    struct StringsWindow {
        bool open = false;    // open the modal next frame
        bool shown = false;   // the modal is up; document shortcuts wait
        std::string query;    // the search
        std::string message;  // the last refusal or import/export result
        bool messageBad = false;
        float scroll = 0;       // rows scrolled, in pixels
        unsigned reported = 0;  // projectStrings().revision() last printed as "strings:" lines
    } strings;

    // The inspector's Import settings: the model the shown object's mesh came
    // from and its sidecar, looked up again about once a second. `editing`
    // holds a scrub until it is released.
    struct ImportPanel {
        std::string mesh;             // the mesh the model was looked up for
        std::filesystem::path model;  // empty: not from an imported model
        splash::ImportSettings settings;
        std::string error;  // the sidecar could not be read
        double checked = -1;
        std::optional<splash::ImportSettings> editing;
        // The import warnings the inspector listed this frame, for scripted checks.
        std::vector<std::string> shown;
        // The Pivot row: why editor::setPivot would refuse the inspected
        // object (empty: it would not), looked up with the rest; the Custom
        // row while it is open and the point typed into it.
        std::optional<std::vector<int>> pivotFor;
        double pivotChecked = -2;
        std::string pivotBlocked;
        // It stays open after an Apply, for the next correction (#526).
        bool pivotCustom = false;
        // How far to move the origin from where it is, in the mesh's space.
        float pivotAt[3] = {0, 0, 0};
        // The In scene button: the Scene view's move handles set pivotAt
        // while the row is on screen (pivotShown: the frame it last was).
        bool pivotHandles = false;
        int pivotShown = -1;
        // Picked this frame, set next (it imports the model again, which can
        // rebuild the object the inspector is drawing): the object, the
        // editor::PivotMode and the Custom point.
        struct PivotRequest {
            std::vector<int> path;
            int mode = 0;
            splash::Vec3 at;
        };
        std::optional<PivotRequest> pivotRequest;
    } importPanel;
    // The inspector's nav Bake details disclosures (Player, Navigation).
    bool navBakeDetails[2] = {false, false};
    // Fixed camera: Bake pressed (run by the viewport, which owns the GL
    // view) and its outcome; Look through pressed; the bake's thumbnail.
    std::optional<editor::ObjectPath> bakeRequest;
    std::optional<editor::ObjectPath> lookThrough;
    std::string bakeStatus;  // "baked <file> layers <n>" or "bake failed: <why>", shown under the button
    struct BakeThumb {
        std::string file;      // project path of the bake's image
        long long stamp = -1;  // its write time when loaded
        unsigned tex = 0;
        int w = 0, h = 0;
    } bakeThumb;
    // Models to import again next frame (a reimport can rebuild the object the
    // inspector is drawing), and the watcher polled about once a second.
    struct Reimport {
        std::filesystem::path model;
        std::optional<bool> wasMerged;
    };
    std::vector<Reimport> reimports;
    editor::ModelWatcher watcher;
    double watchedAt = -1;

    // Models waiting to be imported (dropped, picked, or changed on disk),
    // oldest first, one running at a time: Blender for a .blend, then the
    // file is read and baked on a worker thread while the editor keeps
    // drawing; the status bar shows it with a Cancel button. Once it is
    // built the model is placed (or, for a reimport, the scene updated) here
    // on the UI thread, as one undo step.
    editor::ModelImports imports;
    ImRect importCancel;  // the status bar's Cancel button this frame; empty when not shown
    float importProgress =
        -1;  // the share of the running build done, as the status bar shows it this frame; below 0: not shown
    bool importBusy() const { return imports.busy(); }
    int importFrames() const { return imports.frames(); }

    // Gizmo drag in progress, for the tool in `tool`. Move: handle 0..2 =
    // X/Y/Z arrow, 3 = XZ plane. Rotate: 0..2 = X/Y/Z ring. Scale: 0..2 =
    // X/Y/Z handle, 3 = uniform centre. -1 = none.
    struct GizmoDrag {
        int handle = -1;
        int tool = -1;
        ImVec2 startMouse;
        splash::Vec3 startWorld, startLocal, startHit;
        ImVec2 axisDir;       // unit screen direction of the dragged arrow / scale handle
        float pxPerUnit = 1;  // move: screen pixels per world metre along it, at the object's depth
        // Rotate: the local rotation before the drag, the axis in parent
        // space, the last mouse angle around the centre, the summed angle,
        // and +-1 for which way a screen-angle increase turns the object.
        splash::Quat startRot;
        splash::Vec3 parentAxis;
        splash::Vec3 ringStart;  // world unit vector from the centre to where the ring was grabbed
        float lastAngle = 0, accum = 0, sign = 1;
        // Scale: the local scale before the drag and the handle's screen
        // length, the pixels that double the scale.
        splash::Vec3 startScale;
        float handlePx = 1;
        float shown = 0;  // the value the drag label shows (degrees or factor)
        // Several objects selected (#263): the gizmo sits at their centre
        // (startWorld) and each object moves from where it was.
        struct Item {
            std::vector<int> path;
            splash::Vec3 world;       // its origin, world space
            splash::Transform local;  // its transform
            std::optional<splash::Mat34> parentToWorld;
            splash::Vec3 parentAxis;  // rotate: the turn axis in its parent's space
        };
        std::vector<Item> group;
    } gizmo;
    // A waypoint of the selected agent being dragged in the viewport (-1 = none).
    struct AgentWpDrag {
        int index = -1;
        splash::Vec3 start, startHit;
    } agentWp;
    int agentWpHot = -1;  // the waypoint dot under the mouse or being dragged
    // The selected path's control points drag the same way (object space in the scene).
    AgentWpDrag pathPt;
    int pathPtHot = -1;
    // Terrain sculpting in the Scene view while a terrain is selected:
    // terrainTool is -1 (off) or a splash::TerrainTool.
    int terrainTool = -1;
    splash::TerrainBrush terrainBrush;
    bool terrainRadiusSet = false;  // the radius was typed or dragged; until then it follows the terrain's size
    editor::TerrainStroke terrainStroke;
    // The Paint tool (tool 4, #199): brush settings (not saved) and the stroke in progress.
    editor::PaintBrush paintBrush;
    editor::PaintStroke paintStroke;
    editor::OcclusionBake paintAo;  // the bar's Bake occlusion settings (#305), not saved either

    // Lua files open in the script editor, as tabs beside the Scene and UI.
    ui::ScriptTabs scripts;
    // The UI tab: the canvas editor.
    ui::CanvasView canvasView;
    // The Tilemap tab: the tile painter.
    ui::TilemapView tilemapView;
    // The canvases over the Scene view (#555).
    mainscreen::UiOverlay uiOverlay;
    std::filesystem::path scriptsProject;  // the project they belong to
    unsigned scriptsAssets = 0;            // doc.assetsId() the tabs last matched disk at
    // The Interactable section's Event row: whether the object's script
    // defines onInteract, from its open tab's text or the file on disk (read
    // again at most once a second, or when its time changes).
    struct InteractEvent {
        std::string file;                         // project path it was worked out for
        std::optional<uint64_t> tabRevision;      // set when it came from a tab
        std::filesystem::file_time_type mtime{};  // the file's, when it came from disk
        bool exists = false;
        double checkedAt = -1;
        bool defined = false;
    } interactEvent;

    // Cutscene and animation tracks, docked under the Scene.
    ui::TimelinePanel timeline;
    // The Skinned animation section's preview: the Scene view draws `object`
    // in this pose (editor::ObjectPose::Skin) while `on`. Never saved.
    struct SkinPreview {
        std::string object;
        bool on = false;
        editor::ObjectPose::Skin pose;
        bool playing = false;
        float carry = 0;       // seconds toward the next 30 fps frame while playing
        int drawnFrame = -10;  // ImGui frame the section last drew: the pose shows while it is on screen
    } skinPreview;

    // Inspector texture preview: Source vs PS1, converted off the UI thread.
    ui::TexturePreviewView texPreview;

    // Fixes under a budget meter that went amber or red (VRAM, RAM,
    // Triangles): clicking it opens them. Measured off the UI thread.
    struct MeterFixes {
        editor::MeterFixFinder finder;
        int open = -1;                                    // FixMeter whose list shows, -1 none
        bool openNow = false;                             // open the popup this frame
        int selected = 0;                                 // row whose before/after shows
        std::array<ImRect, editor::kFixMeters> meters{};  // status bar rects
        // Before/after thumbnails of the selected texture fix.
        editor::TexturePreviewer before, after;
        unsigned beforeTex = 0, afterTex = 0, beforeGen = 0, afterGen = 0;
    } meterFixes;

    // The bottom dock under the middle panel holds the Project panel and,
    // while they are open, the Timeline and the Frame debugger as tabs; one
    // shows at a time, all at PlayTools::dockHeight. With the console docked (PlayTools::consoleDocked)
    // Play's output is a Console tab there too.
    enum class BottomTab { Project, Timeline, Frame, Console, Debugger } bottomTab = BottomTab::Project;
    // The Console tab: where it was placed this frame, and whether Play ran
    // last frame (a new Play raises it).
    ImRect consoleRect;
    bool layoutDragged = false;  // the dock's height or a column's width changed since it was last saved
    bool consoleWasRunning = false;
    bool timelineWasOpen = false;  // to raise the Timeline tab when something opens it
    unsigned timelineShows = 0;
    // The Frame tab: a captured GPU frame, replayed and inspected.
    ui::FramePanel frame;
    bool frameWasOpen = false;
    unsigned frameShows = 0;
    // The Debugger tab: shown while a Play's engine runs its Lua debugger,
    // raised at each stop. The project's breakpoints (editor/luadebug.hh),
    // loaded with the project and saved on each gutter click.
    ui::DebuggerPanel debugger;
    bool debuggerWasOpen = false;
    unsigned debuggerShows = 0;
    editor::Breakpoints breakpoints;
    std::filesystem::path breakpointsProject;
    // The Project panel under the middle panel, and the inspector's asset
    // fields drawn this frame, clipped to what shows: an asset dragged from
    // the panel and released on one of them is assigned to it.
    ui::AssetBrowser assets;
    struct AssetSlotTarget {
        ImRect rect;
        int slot;  // main_screen's AssetSlot, or -1 for the Model field
        std::vector<int> path;
        int index = -1;                      // the material a Texture field sets, -1 when the slot has one
        std::vector<std::vector<int>> many;  // the multi-object inspector's: every selected object
    };
    std::vector<AssetSlotTarget> assetSlots;
    // Panels in OS windows of their own (#345): the shell raises a panel's
    // window when this asks (the status bar's Play entry with the output out,
    // a panel just sent out, the Timeline opened while it is out).
    std::array<bool, editor::kDetachPanels> raisePanel{};
};

// Draws the main screen for `doc` filling `size`. Returns the title-bar
// rect so the platform layer can make it draggable.
ImRect drawMainScreen(State& state, editor::Document& doc, viewport::Ps1View& view, ImVec2 size);

// Panels out of the main window (#345): the Game view, Play's output, the
// Scene, the Inspector, the Project panel, the Timeline and the Scene view
// (the 3D viewport). The saved part
// (out or not, where) is Play's tools' (editor::PlayTools::window); the shell
// opens a window for each panel while panelWindowWanted says, draws it with
// drawPanelWindow in an ImGui context of its own filling `size`, and closing
// the window calls setPanelDetached(false). The main window gives an absent
// panel's room to the others.
editor::PanelWindow& panelWindow(State& state, editor::DetachPanel panel);
bool panelWindowWanted(const State& state, editor::DetachPanel panel);
void setPanelDetached(State& state, editor::DetachPanel panel, bool detached);
void drawPanelWindow(State& state, editor::Document& doc, viewport::Ps1View& view, editor::DetachPanel panel,
                     ImVec2 size);

}  // namespace mainscreen
