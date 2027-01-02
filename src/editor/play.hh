// Play: export the open scene where psxsplash's PCdrv loader looks for it and
// boot it in pcsx-redux. This half has no SDL; the process lives in the app.
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <vector>

#include "disc.hh"
#include "editor/document.hh"
#include "editor/gizmo.hh"
#include "editor/panel_window.hh"
#include "splashpack.hh"

namespace editor {

// The programs Play runs. `bios` is optional: empty lets pcsx-redux use its own.
// `disc` is the CD-ROM build of psxsplash that Export puts on the disc.
// overlayPerf and overlayRooms pick the psxsplash build Play and Run on
// hardware boot: one with the FPS counter, heap bar and profiler, the room wireframe,
// or both (see overlayEngine). The disc never gets them. bootLogo off makes
// them boot the build without psxsplash's boot logo (the -nologo one beside
// it, see engineFor); the disc follows the project's own disc setting.
// What Play plugs in for each player, and whether it plugs a multitap into
// port 1 or 2. Only Play uses it: the exported game reads whatever is in
// the console's ports. Players 1 and 2 are ports 1 and 2; 3 to 5 port 1's
// multitap slots B to D, 6 to 8 port 2's, which hold a pad or nothing.
enum class PlayDevice { Pad, Analog, Mouse, None };
inline constexpr int kPlayInputPlayers = 8;
struct PlayInput {
    std::array<PlayDevice, kPlayInputPlayers> device{};  // all Pad
    std::array<bool, 2> multitap{};
    bool operator==(const PlayInput&) const = default;
};
// "pad", "analog", "mouse", "none".
const char* playDeviceName(PlayDevice d);

struct PlayTools {
    std::filesystem::path redux, psxsplash, bios, disc;
    // Export for the Web: the folder of a pcsx-redux web (WebAssembly) build.
    std::filesystem::path reduxWeb;
    std::string port;  // Run on hardware: a serial port, or tcp:HOST:PORT
    bool overlayPerf = false, overlayRooms = false;
    bool bootLogo = true;
    // Play boots 1 console, or 2 to kMaxPlayers linked ones. 2 are linked
    // to each other over SIO1 (editor/linkplay.hh) unless `relay` is on;
    // 3 or more always go through the editor's relay (editor/relay.hh).
    int players = 1;
    bool relay = false;
    // How the Game view shows the frame (editor/tv_preview.hh): the safe-area
    // guides, 4:3 like a TV or integer scaled, and the RGB, S-video or
    // composite look (a tv::Look). uiSafeArea: the guides on the UI canvas.
    // uiBorders: the border around each of its elements.
    bool safeArea = false, tvAspect = true;
    // Whether Play's consoles dither (pcsx-redux's emulator.Dither, which it
    // reads once, at startup; editor::prepareConsole writes it).
    bool dither = true;
    // Whether Play's consoles draw polygons as wireframe (pcsx-redux's
    // emulator.PolygonMode, 1 or 0; read at startup like Dither). Not the
    // Scene view's own wireframe.
    bool wireframe = false;
    int look = 0;
    // The Game view's tag, display bar and hints: over the picture (0), in
    // strips above and below it (1), or over it only while the pointer is
    // on the view (2). gameCrop: the picture cropped to action safe (1, the
    // central 90%) or title safe (2, 80%), 0 shows it whole. gameFps: the
    // game's frame rate beside the tag.
    int gameOverlay = 0, gameCrop = 0;
    bool gameFps = false;
    bool uiSafeArea = false, uiBorders = true;
    // The canvases over the Scene view (#555): 0 hidden, 1 scene and UI, 2 UI only.
    int uiOverlay = 0;
    // Where the Game view and Play's output show (#345): gameEveryTab keeps
    // the Game view beside the UI, Tilemap and script tabs too (off: on the
    // Scene tab only); consoleDocked shows the output in a Console tab of
    // the bottom dock instead of a popup off the status bar.
    bool gameEveryTab = true, consoleDocked = false;
    // How high the bottom dock is, whichever tab is in front (#524).
    float dockHeight = 220;
    // The widths of the Scene panel and the Inspector, dragged at their inner
    // edge (#555); these are their first widths.
    float treeWidth = 272, inspectorWidth = 352;
    // The Game view, the output, the Scene, the Inspector, the Project panel,
    // the Timeline and the Scene view in OS windows of their own (#345,
    // editor/panel_window.hh): out or not, and where each window was.
    PanelWindow gameWindow, consoleWindow, sceneWindow, inspectorWindow, projectWindow, timelineWindow, viewWindow;
    // The one for `panel` (in DetachPanel order).
    std::array<PanelWindow*, kDetachPanels> windows() {
        return {&gameWindow,    &consoleWindow,  &sceneWindow, &inspectorWindow,
                &projectWindow, &timelineWindow, &viewWindow};
    }
    PanelWindow& window(DetachPanel panel) { return *windows()[size_t(panel)]; }
    const PanelWindow& window(DetachPanel panel) const {
        return *const_cast<PlayTools*>(this)->windows()[size_t(panel)];
    }
    // The inspector's Scale lock (#264): one axis edited scales all three.
    bool scaleLock = false;
    SnapSteps snapSteps;  // the Scene view's gizmos
    PlayInput input;
};
inline constexpr int kMaxPlayers = 10;
// Whether a Play with these tools runs its consoles through the relay.
inline bool usesRelay(const PlayTools& t) { return t.players >= 3 || (t.players == 2 && t.relay); }

// key=value lines: redux=, reduxweb=, psxsplash=, bios=, disc=, port=, overlay_perf=,
// overlay_rooms=, boot_logo= (1 or 0), players= (1 to kMaxPlayers, clamped),
// relay= (1 or 0), game_safe_area= (1 or 0), game_aspect= (4:3 or integer;
// square, saved before integer scaling, reads as integer), game_dither= (1 or 0),
// game_wireframe= (1 or 0),
// game_look= (rgb, svideo or composite), game_overlay= (over, strip or hover),
// game_crop= (none, action or title), game_fps= (1 or 0), ui_safe_area= (1 or 0),
// ui_borders= (1 or 0),
// scale_lock= (1 or 0), snap_steps= (move,turn,scale), game_every_tab= (1 or 0), console_docked= (1 or 0),
// dock_height= (pixels at 1x),
// <panel>_detached= (1 or 0) and <panel>_window= (x,y,w,h in screen
// coordinates; written only once placed) for each of game, console, scene,
// inspector, project, timeline and view (the 3D Scene view),
// play_devices= (8 comma-separated playDeviceName()s) and multitap= (two
// 1s or 0s, "1,0"). A missing file or key reads as empty or off, but
// boot_logo, game_dither and game_every_tab as on, players as 1 (also for a
// value that is not a number) and game_aspect as 4:3; an unknown
// game_overlay or game_crop as over and none; a play_devices entry that is
// missing or unknown as pad; a snap step that is missing or not a number as
// SnapSteps has it.
PlayTools loadPlayTools(const std::filesystem::path& file);
bool savePlayTools(const std::filesystem::path& file, const PlayTools& tools);

// The names game_overlay= and game_crop= take, from the PlayTools values
// (clamped), and back (-1 for an unknown name).
const char* gameOverlayName(int overlay);
int gameOverlayFromName(const std::string& name);
const char* gameCropName(int crop);
int gameCropFromName(const std::string& name);

// Where the Game view's Screenshot goes: `dir`/<stem>_NNN.png, the first
// number from 001 with no file there yet.
std::filesystem::path nextScreenshotPath(const std::filesystem::path& dir, const std::string& stem);

// Fills empty entries from SPLASHEDIT_REDUX, SPLASHEDIT_REDUX_WEB, SPLASHEDIT_PSXSPLASH,
// SPLASHEDIT_BIOS, SPLASHEDIT_DISC_ENGINE and SPLASHEDIT_PORT, then from the copies shipped in
// `bundle` (the directory holding the editor: redux/ and engine/), then looks
// for pcsx-redux on PATH.
PlayTools withDefaults(PlayTools tools, const std::filesystem::path& bundle = {});

// The psxsplash build with the overlays asked for, beside `engine`:
// <stem>-perf, <stem>-rooms or <stem>-perf-rooms with engine's extension;
// `engine` itself with neither. `nologo` adds -nologo last, the build
// without the boot logo (psxsplash-perf-rooms-nologo.ps-exe). With any of
// them asked for, a variant's name given as `engine` names the same family
// as the plain build; with none, `engine` is returned as it is.
std::filesystem::path overlayEngine(const std::filesystem::path& engine, bool perf, bool rooms, bool nologo = false);

// Build > Performance Map's engine: <stem>-profiler beside `engine` (a
// PROFILER=1 PCdrv build, psxsplash-profiler.ps-exe), for `engine` or any
// of its overlay or -nologo variants; empty for an empty `engine`. Its
// walk prints the readings the map paints (editor/perfmap.hh).
std::filesystem::path profilerEngine(const std::filesystem::path& engine);

// The same for the disc build: <stem>-nologo beside `disc` with `nologo`
// (psxsplash-cdrom-nologo.ps-exe, also for a -nologo `disc`), else `disc`.
std::filesystem::path discEngine(const std::filesystem::path& disc, bool nologo);

// The build Play and Run on hardware boot for `effective` (withDefaults'
// result): overlayEngine of its psxsplash, whether or not that file exists,
// so a missing overlay build is reported rather than booted without. With
// bootLogo off it is the -nologo build when that file exists; when it does
// not (a psxsplash picked by hand, without one beside it) the build with
// the logo boots instead and `note`, when given, says why. `note` is
// cleared otherwise.
std::filesystem::path engineFor(const PlayTools& effective, std::string* note = nullptr);

// The disc build Export writes for `disc` (withDefaults' disc) and the
// project's DiscSettings::bootLogo, falling back to `disc` the same way.
std::filesystem::path discEngineFor(const std::filesystem::path& disc, bool bootLogo, std::string* note = nullptr);

// A warning when `exe` is the wrong psxsplash loader for its use, else empty:
// Play and Run on hardware load scenes over PCdrv (`disc` false), a disc
// image reads them from the CD (`disc` true). The two builds differ only in
// LOADER=cdrom and both boot to the logo, so a swapped file stops there with
// no other sign. An archive build does both, and a file that is not an exe
// says nothing.
std::string engineLoaderNote(const std::filesystem::path& exe, bool disc);
// The same from the engine's EngineInfo, `exe` naming it in the note.
std::string engineLoaderNote(const splash::EngineInfo& info, const std::filesystem::path& exe, bool disc);

// splash::engineInfo(exe), read again only when the file changes (its path,
// size or modification time), for callers that ask every frame.
class EngineInfoCache {
  public:
    const splash::EngineInfo& get(const std::filesystem::path& exe);

  private:
    bool m_valid = false;
    std::filesystem::path m_path;
    std::uintmax_t m_size = 0;
    std::filesystem::file_time_type m_time{};
    splash::EngineInfo m_info;
};

// Whether `file` holds "probe:net", the name psxsplash's Net.Connect() opens
// over PCDRV to ask for host networking (psxsplash#121). A psxsplash build
// that has it can reach a server over PCDRV tcp://; a pcsx-redux that has it
// answers it (its -pcdrvnet). False for a file it cannot read. Measured: a
// redux without -pcdrvnet takes the flag without a word and boots as without
// it, so the console would wait on SIO1 with no client set; this is how Play
// tells one from the other before it asks for the flag.
bool hasPcdrvNet(const std::filesystem::path& file);

// How Play's relayed consoles reach the relay. `pcdrvNet`: through PCDRV
// tcp:// to the relay's raw port 6699 (psxsplash's Net.Connect() default),
// started with -pcdrvnet and no SIO1 client; else as redux's SIO1 client.
// `note` says why not when the engine has the socket but redux does not.
struct RelayWire {
    bool pcdrvNet = false;
    std::string note;
};
// For `effective` (withDefaults' result): the build engineFor boots and its redux.
RelayWire relayWire(const PlayTools& effective);

// A warning for booting `engine` on the scene_*.splashpack files in `dir`,
// empty when it reads them all. An engine names the newest splashpack it
// reads in its "Scene is newer than this engine (splashpack vN newest)"
// message; a build without that text predates the check, so it is flagged
// on a v28 pack (blob shadows), the newest format it can be too old for.
std::string engineVersionNote(const std::filesystem::path& engine, const std::filesystem::path& dir);

// One line per thing Play still needs; empty when it can run.
std::vector<std::string> missingTools(const PlayTools& tools);

// The same for Export: only the disc build.
std::vector<std::string> missingDiscTools(const PlayTools& tools);

// The same for Run on hardware: the psxsplash build and a port.
std::vector<std::string> missingHardwareTools(const PlayTools& tools);

// Writes dir/scene_<i>.{splashpack,vram,spu} (and .geo when it streams) for
// each scene in order, the names psxsplash's PCdrv loader opens: the game
// starts in scene 0 and Lua's Scene.Load(i) opens scene i. Scene files from
// an earlier export numbered past the last scene are removed. With more than
// one scene, each error and warning starts with its scene's index and, when
// `names` gives one, its name ("scene 1 (cave): ..."). The stats are scene 0's.
// Every scene packs VRAM with the project's vram.json (loadVramSettings),
// as does reloadForPlay. When every scene exports, the same files also go
// into dir/psxsplash.bin (splash::writePcdrvImage), which psxsplash's archive loader
// reads over PCdrv, with the songs of the project's disc settings (one that fails is a warning); a
// PCdrv-loader build from before it reads the files.
splash::ExportResult exportForPlay(const std::vector<const splash::Scene*>& scenes,
                                   const std::filesystem::path& projectRoot, const std::filesystem::path& dir,
                                   const std::vector<std::string>& names = {});
// The same for one scene, as scene 0.
splash::ExportResult exportForPlay(const splash::Scene& scene, const std::filesystem::path& projectRoot,
                                   const std::filesystem::path& dir);

// The scenes of a build, loaded in `files` order (project-relative paths, as
// buildScenes gives them). The entry naming `openFile` is `open` itself, so
// unsaved edits are what plays; every other is read from `project`. A file
// that does not load is an error naming it. `names` are the file stems.
struct BuildScenes {
    std::vector<splash::Scene> scenes;
    std::vector<std::string> names;
    std::vector<std::string> errors;
    std::vector<const splash::Scene*> pointers() const;
};
BuildScenes loadBuildScenes(const std::filesystem::path& project, const std::vector<std::filesystem::path>& files,
                            const std::filesystem::path& openFile, const splash::Scene& open);

// What a finished Play, Run on hardware or Export build over the build list
// reported, for the Problems popup: its errors and warnings minus those the
// open scene's live export already lists. `openTag` is the open scene's
// splash::sceneTag in that build ("" when it is the only scene), or nullopt
// when the open scene is not in the build list, so nothing is left out.
struct BuildReport {
    std::string what;  // "Play", "Run on hardware", "Export"
    size_t scenes = 0;
    std::vector<std::string> errors, warnings;
    bool empty() const { return errors.empty() && warnings.empty(); }
};
BuildReport buildReport(const std::string& what, size_t scenes, const splash::ExportResult& build,
                        const std::optional<std::string>& openTag, const splash::ExportResult* live);

// A failed build's status line: "<what>: <first error>", or "<what>, N
// errors: <first error>" when there are more (the count first, so a status
// bar that cuts the line still shows it).
std::string buildFailure(const std::string& what, const splash::ExportResult& build);

// Live edits while the game runs. psxsplash re-reads dir/reload.flag every
// few frames when it existed at boot, and reloads the scene in place when its
// contents change. writeReloadFlag stores `generation` there; reloadForPlay
// exports `scene` as scene `index` into dir/next, moves its files over
// dir/scene_<index>.*, rewrites dir/psxsplash.bin (splash::writePcdrvImage; the
// archive loader rereads its index on the flag), then bumps the flag; the
// other scenes' files are left as they are. A scene that needs a feature the
// running game gave to the heap is an error. A failed export leaves the
// running scene's files alone.
bool writeReloadFlag(const std::filesystem::path& dir, unsigned generation);
splash::ExportResult reloadForPlay(const splash::Scene& scene, const std::filesystem::path& projectRoot,
                                   const std::filesystem::path& dir, unsigned generation, size_t index = 0);

// What a development (PCdrv) psxsplash reports using, from its line
// "psxsplash: render peak depth D of N, bump B of M".
struct RenderPeak {
    int depth = 0;
    uint32_t orderingTable = 0, bump = 0, bumpSize = 0;
};
// Parses one output line; false if it is not a peak report.
bool parseRenderPeak(const std::string& line, RenderPeak* out);

// What a development psxsplash reports losing or bending over its last 60
// frames, from its line "psxsplash: render lost ot O skinnear S leaf L clamp C
// of T tris", printed only when one of them is not 0: triangles not drawn
// because they are past the ordering table (the draw distance), skinned
// triangles not drawn because a corner is too close to the camera, pieces of
// near-camera triangles drawn from rough corners after splitting gave up, and
// triangles whose corners were pulled in to the rasterizer's screen-edge
// limit; out of `tris` triangles considered. Newer engines add fields after
// `tris`; of those, "full F" counts world triangles not drawn because the
// frame's primitive buffer (the bump allocator) ran out of room, 0 when an
// older engine leaves it out.
struct RenderLost {
    uint32_t ot = 0, skinNear = 0, leaf = 0, clamp = 0, tris = 0, full = 0;
    bool any() const { return ot || skinNear || leaf || clamp || full; }
};
// Parses one output line; false if it is not a render lost report.
bool parseRenderLost(const std::string& line, RenderLost* out);
// The causes that are not 0, in plain words, most harmful first, e.g.
// "9 triangles dropped, primitive buffer full, 40 past the draw distance, 3
// skinned too close to the camera,
// 12 near-camera pieces drawn rough"; empty when none is.
std::string describeRenderLost(const RenderLost& lost);
// Each field the larger of a's and b's: the worst report per cause, as a
// Play session's maxima.
RenderLost maxRenderLost(const RenderLost& a, const RenderLost& b);

// Play's disc in `dir` from the project's disc.json tracks and movies
// (splash::writePlayDisc): dir/playdisc.cue, kept when they are unchanged,
// removed when there are none (a file that fails is a warning, not an error).
// The movies go on only when `engine` is a psxsplash that opens them over
// PCdrv (playsMoviesOverPcdrv); otherwise a warning says to build a disc image.
splash::PlayDisc discForPlay(const std::filesystem::path& projectRoot, const std::filesystem::path& dir,
                             const std::filesystem::path& engine);
// True when the psxsplash build `exe` plays movies from a disc in the drive
// while it reads its scenes over PCdrv (it says so at boot); false when it
// cannot be read or is older.
bool playsMoviesOverPcdrv(const std::filesystem::path& exe);

// Program and arguments that boot psxsplash on the files in `dir`. With a
// `captureScript` (the editor's assets/framecapture.lua) redux also runs it
// (-dofile), which answers capture requests (requestCapture), and
// livestate.lua beside it (editor/livestate.hh). With a
// `console` directory (editor::consoleDir; Play passes one for every
// console, 1 or more) redux reads its settings there (-portable) and, with a
// captureScript, runs console/capturedir.lua first, so the capture files
// live in `console`.
// When dir/playdisc.cue is there (discForPlay) the PCdrv flags are followed by
// -iso and it: the project's CD-DA music and movies in the drive, scenes still
// over PCdrv.
// `pcdrvNet` adds -pcdrvnet after the PCdrv flags: a relayed console whose
// game reaches the relay over PCDRV tcp:// (relayWire).
std::vector<std::string> reduxCommand(const PlayTools& tools, const std::filesystem::path& dir,
                                      const std::filesystem::path& captureScript = {},
                                      const std::filesystem::path& console = {}, bool pcdrvNet = false);

// The Disc section's Preview boot screen: the real BIOS (`tools.bios`) booting
// `cue`, a disc of the licence alone (splash::writeLicenceImage), in
// pcsx-redux with no window (-no-ui) and its default settings, the user's
// neither read nor written (-testmode -safe), the BIOS's own boot screens
// played (-no-fastboot), running `script` (assets/licencepreview.lua), which
// writes its one screenshot into `dir` (passed as -pcdrvbase; PCdrv stays
// off) and quits.
std::vector<std::string> licencePreviewCommand(const PlayTools& tools, const std::filesystem::path& cue,
                                               const std::filesystem::path& dir, const std::filesystem::path& script);

// "" when `bios` can run the preview, else why not: none set, not there or
// unreadable, or OpenBIOS (pcsx-redux's own, which has no Sony boot screen;
// its images carry the string "OpenBIOS").
std::string licencePreviewBiosError(const std::filesystem::path& bios);

// A pcsx-redux screenshot as RGBA8 rows top-down, alpha 255: `raw` of
// width * height 16-bit words (little-endian 1555, red in the low 5 bits,
// each channel c * 255 / 31 rounded down), else of width * height RGB byte
// triples. Empty for any other size.
std::vector<uint8_t> decodeScreenshot(const std::vector<uint8_t>& raw, int width, int height);

// What licencepreview.lua left in `dir`: preview.txt ("<width> <height>
// <bpp>") and preview.raw, decoded. False with `error` set when preview.txt
// is missing (preview.err's text when there is one) or does not match the
// raw's size.
struct LicencePreview {
    int width = 0, height = 0;
    std::vector<uint8_t> rgba;
};
bool readLicencePreview(const std::filesystem::path& dir, LicencePreview& out, std::string& error);

// Frame capture while Play runs: the editor writes capture.flag in the Play
// directory; framecapture.lua, polling for it every 10 vsyncs, records one
// frame with redux's GPU dump recorder into capture.gpd (written whole, then
// renamed into place) and deletes the flag, or writes why it could not to
// capture.err. requestCapture() clears any earlier answer and writes the flag.
bool requestCapture(const std::filesystem::path& dir, std::string* error);
enum class CaptureState { Waiting, Done, Failed };
// Pause while Play runs: framecapture.lua pauses the emulation while
// pause.flag is in `dir` and resumes it when the flag goes. Writes or
// removes the flag; false with `error` set when it cannot.
bool requestPause(const std::filesystem::path& dir, bool paused, std::string* error);
// Done: the capture is `dir`/capture.gpd. Failed: `message` says why.
CaptureState pollCapture(const std::filesystem::path& dir, std::string* message);

}  // namespace editor
