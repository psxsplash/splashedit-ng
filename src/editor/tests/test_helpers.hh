// Headless tests for the editor's document model: the undo history and the
// viewport's ray picker and gizmo maths. No SDL, no GL. Run through CTest (`ctest`).
//
// Shared by the *_tests.cpp files: the includes they all had, the CHECK
// macro on top of GoogleTest, and the helpers more than one file uses.
#pragma once

#include <algorithm>
#include <array>
#include <atomic>
#include <bit>
#include <chrono>
#include <condition_variable>
#include <cstring>
#include <deque>
#include <map>
#include <mutex>
#include <thread>
#include <unordered_set>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iterator>
#include <vector>
#include <set>
#include <string>
#include <system_error>
#ifndef _WIN32
#include <csignal>
#include <cstdlib>
#include <netinet/in.h>
#include <poll.h>
#include <sys/socket.h>
#include <sys/types.h>
#include <unistd.h>
#endif

#include "editor/asset_browser.hh"
#include "editor/blocks_edit.hh"
#include "editor/asset_fields.hh"
#include "editor/catalog.hh"
#include "editor/document.hh"
#include "editor/file_cache.hh"
#include "editor/hardware.hh"
#include "editor/gizmo.hh"
#include "editor/live_export.hh"
#include "editor/song_sizes.hh"
#include "editor/luadebug.hh"
#include "editor/meter_fixes.hh"
#include "editor/log_view.hh"
#include "editor/lua_editor.hh"
#include "editor/memcard.hh"
#include "editor/sprites.hh"
#include "editor/terrain_edit.hh"
#include "editor/tilemap.hh"
#include "editor/model_import.hh"
#include "editor/pick.hh"
#include "editor/panel_window.hh"
#include "editor/play.hh"
#include "editor/host_input.hh"
#include "editor/linkplay.hh"
#include "editor/relay.hh"
#include "editor/jumplist.hh"
#include "editor/project.hh"
#include "editor/psxmon.hh"
#include "editor/serial.hh"
#include "editor/skin_clips.hh"
#include "editor/palette_edit.hh"
#include "editor/texture_preview.hh"
#include "editor/strings_edit.hh"
#include "editor/timeline.hh"
#include "editor/frame_rate.hh"
#include "editor/tv_preview.hh"
#include "editor/unirom.hh"
#include "editor/vertex_ao.hh"
#include "editor/vertex_paint.hh"
#include "audio.hh"
#include "background.hh"
#include "blend.hh"
#include "blocks.hh"
#include "luacompile.hh"
#include "luascan.hh"
#include "path.hh"
#include "strings.hh"
#include "simplify.hh"
#include "editor/mesh_bounds.hh"
#include "editor/pivot.hh"
#include "editor/player_view.hh"
#include "editor/ui_canvas.hh"
#include "ui/dialog_gate.hh"
#include "ui/window_chrome.hh"
#include "ui/ui_scale.hh"
#include "ui/list_reorder.hh"
#include "ui/list_scroll.hh"
#include "ui/about_supporters.hh"
#include "ui/popup_place.hh"
#include "ui/scrub.hh"
#include "ui/number_expr.hh"
#include "ui/colour_hex.hh"
#include "ui/icons.h"
#include "budget.hh"
#include "decal.hh"
#include "disc.hh"
#include "player.hh"
#include "webexport.hh"
#include "licencesim.hh"
#include "licencetmd.hh"
#include "font.hh"
#include "navregion.hh"
#include "walkin.hh"
#include "rooms.hh"
#include "splashpack.hh"
#include "particles.hh"
#include "shadow.hh"
#include "texture.hh"
#include "vrampacker.hh"
#include "unity_import.hh"
#include "vrampacker.hh"
#include "worldstream.hh"
#include "gpu_raster.hh"
#include "gpudump.hh"

#include <nlohmann/json.hpp>

#include <gtest/gtest.h>

namespace edtest {

extern int g_failures;
extern int g_checks;
extern std::filesystem::path g_outDir;  // next to the executable, inside the build tree

#define CHECK(cond)                                                                \
    do {                                                                           \
        ++::edtest::g_checks;                                                      \
        if (!(cond)) {                                                             \
            ++::edtest::g_failures;                                                \
            ADD_FAILURE_AT(__FILE__, __LINE__) << "CHECK failed: " #cond;          \
        }                                                                          \
    } while (0)

splash::Object named(const char* name, float x = 0);
// Scene: A, B (with child B1), C.
splash::Scene sample();
void setX(editor::Document& d, const editor::ObjectPath& p, float x, const std::string& key);
// An axis-aligned box as 12 triangles.
void addBox(editor::PickMesh& m, int object, splash::Vec3 c, float h);
bool near(float a, float b);
bool nearV(splash::Vec3 a, splash::Vec3 b, float eps = 1e-5f);
// ---- Play's relay (editor/relay.hh) ----

namespace rl = editor::relay;

std::vector<uint8_t> helloFrame(uint32_t scene, uint16_t seq = 1, uint32_t magic = rl::kMagic);
// The HelloAcks among `frames`.
std::vector<rl::HelloAckPayload> acksIn(const std::vector<rl::Frame>& frames);
// What a console on the hub sends, through its wire, in pieces of `chunk` bytes.
void wireIn(rl::Hub& h, int conn, rl::WireCodec& codec, const std::vector<uint8_t>& bytes, size_t chunk, double now);
// Block scripts: the Lua each block makes, parenthesised only where Lua's
// precedence needs it, decimals as fixed-point fractions, hats merged per
// event, every error located, and the file format byte-stable.
splash::Block blk(const char* op, const char* field = "", std::vector<splash::Block> args = {},
                  std::vector<std::vector<splash::Block>> bodies = {});
splash::Block bnum(const char* v);
splash::BlockScript blockScript(std::vector<splash::BlockVariable> vars, std::vector<std::vector<splash::Block>> stacks);
// The block editor's model: where blocks sit, what a point hits, the edits
// and the kind rules they keep, undo, new blocks' defaults. Text is 7 px a
// character here.
float blkWidth(std::string_view s);
bool blkInside(const editor::blk::Rect& a, const editor::blk::Rect& b);
// A robot like testPlaceModel's: Body (moved 1 along X) holding Arm, each
// drawing one triangle, with a material of the given colour.
std::string robotGltf(float red, bool twoTriangles = false);
// A flat square of `size` metres, two triangles facing up.
splash::NavMesh bakePlane(float size, std::vector<std::string>& errors);
// editMany: one undo step over several objects.
namespace lua = editor::lua;

bool hasItem(const lua::Completions& c, const char* label, lua::ItemKind kind);
// Timeline model: every edit one undo step, keys kept sorted, and sampling
// matching psxsplash's interpolation.cpp.
bool near3(const editor::KeyValue& v, float x, float y, float z);
splash::CutsceneTrack trackOf(splash::TrackType type, std::initializer_list<std::pair<int, float>> keys,
                              splash::Interp interp = splash::Interp::Linear);
// The model import queue: models are read and baked on a worker thread into
// a temporary folder, one at a time in the order asked, and only applying the
// result changes the project and the scene. Cancel and a scene change drop an
// import with nothing changed.
// TMPDIR pointed at a folder of the test's own while it lives, so the
// temporary folders counted are this process's (std::filesystem::
// temp_directory_path honours TMPDIR on POSIX and TMP on Windows), not other
// processes' on a busy machine.
struct ScopedTmpdir {
#ifdef _WIN32
    static constexpr const char* kVar = "TMP";
#else
    static constexpr const char* kVar = "TMPDIR";
#endif
    std::optional<std::string> old;
    explicit ScopedTmpdir(const std::filesystem::path& dir) {
        std::error_code ec;
        std::filesystem::create_directories(dir, ec);
        if (const char* v = std::getenv(kVar)) old = v;
        set(dir.string().c_str());
    }
    ~ScopedTmpdir() { set(old ? old->c_str() : nullptr); }
    static void set(const char* v) {
#ifdef _WIN32
        _putenv_s(kVar, v ? v : "");
#else
        if (v) setenv(kVar, v, 1);
        else unsetenv(kVar);
#endif
    }
};

std::set<std::string> importTemps();
std::string fileBytes(const std::filesystem::path& p);
// True when a and b hold the same points (to 1e-4) and are not empty; prints both lists to stderr when not.
bool samePoints(const std::vector<splash::Vec3>& a, const std::vector<splash::Vec3>& b);
// A w x h image whose pixel (x, y) is px(x, y) with y counted from the top.
template <typename Px>
splash::Image imageTopFirst(int w, int h, Px px) {
    splash::Image img;
    img.width = w, img.height = h;
    img.pixels.resize(size_t(w) * h);
    for (int y = 0; y < h; y++)
        for (int x = 0; x < w; x++) img.pixels[size_t(y) * w + x] = px(x, h - 1 - y);  // top row first
    return img;
}
// Writes `text` to `p`, making its folder first.
void makeTextFile(const std::filesystem::path& p, const std::string& text);
// How many of the generated block scripts `sources` compile for the PS1; each that does not is printed.
int compiledBlocks(const std::vector<std::string>& sources);
// The first object named `name` in `sc`'s tree, depth first; null when none is.
splash::Object* findNamed(splash::Scene& sc, const std::string& name);
// tests/sprite copied afresh into `project` and its scene loaded, each mesh
// pointed at the courtyard's crate mesh and texture.
splash::Scene spriteTestScene(const std::filesystem::path& project);
// ---- Texture preview (inspector side-by-side)

// The VRAM image an export's .vram file describes: atlases and CLUTs placed.
std::vector<uint16_t> vramFromFile(const std::filesystem::path& file);
// ---- UI canvas editor (ui_canvas.hh)

splash::UIElement uiBox(const char* name, int x, int y, int w, int h);
// A canvas "hud": back (0..99 x 0..49), front (50..149 x 20..69), a hidden
// box over both and a diagonal line; and a second canvas "menu".
splash::Scene uiScene();
// tests/ui/ui.scene as psxsplash draws it: tests/ui/ui-runtime.png is frame
// 300 of tests/boot/boot.sh (pcsx-redux, psxsplash 669fb6b). The preview must
// match it pixel for pixel in 15-bit colour: both Inter fonts (the body text
// lighter than its colour, the GPU's tint doubling), the system font, the
// progress bar, the image, the line and the anchored boxes.
// ---- Per-element UI blend (#312)

const splash::UIBlend kAllBlends[] = {splash::UIBlend::Opaque, splash::UIBlend::Half, splash::UIBlend::Add,
                                      splash::UIBlend::Subtract, splash::UIBlend::AddQuarter};

// ---- Frame debugger: GPU dumps (core/gpudump) and the rasterizer (core/gpu_raster).

std::vector<uint32_t> gpdPacket(uint8_t type, std::vector<uint32_t> words);
// The magic, then `packets` (already framed), as file bytes.
std::vector<uint8_t> gpdBytes(const std::vector<std::vector<uint32_t>>& packets);
uint32_t gpdXY(int x, int y);
// A dump whose restore part resets the GPU and opens the whole of VRAM as
// the drawing area, then `frame` as the live GP0 traffic and a VSync.
gpudump::CommandList gpdFrame(const std::vector<uint32_t>& frame, std::vector<uint32_t> state = {});
gpuraster::Gpu gpdRender(const std::vector<uint32_t>& frame, std::vector<uint32_t> state = {},
                         gpuraster::Options options = gpuraster::Options());
float dist(splash::Vec3 a, splash::Vec3 b);
}  // namespace edtest

// ---- Rooms and portals
namespace roomtest {
namespace fs = std::filesystem;

uint16_t rd16(const std::string& b, size_t at);
int16_t rdi16(const std::string& b, size_t at);
int32_t rd32(const std::string& b, size_t at);
splash::Object meshObject(const char* name, const char* mesh, splash::Vec3 pos, bool walkable);
splash::Object roomObject(const std::string& name, splash::Vec3 pos, splash::Vec3 size);
// Two 6 x 2 x 6 rooms side by side along X (A at x -3, B at x +3) with a
// portal between them facing -X (so the exporter has to flip it), a floor
// in each room, one triangle straddling the boundary and a quad far away
// from both. A Navigation object bakes nav on the floors.
splash::Scene twoRooms(const fs::path& project);
std::string readAll(const fs::path& p);
bool hasError(const splash::ExportResult& r, const std::string& part);
}  // namespace roomtest

namespace disctest {
namespace fs = std::filesystem;

std::vector<uint8_t> bytesOf(const fs::path& p);
void writeBytes(const fs::path& p, const std::vector<uint8_t>& b);
uint64_t fnv(const uint8_t* p, size_t n);
// The six accepted licence sizes, built from the psxsplash licence: 12
// sectors as the file has them, 16 with sectors 0-3 again as 12-15.
std::vector<std::vector<uint8_t>> fixtures();
bool sameSectors(const std::vector<splash::LicenceSector>& a, const std::vector<splash::LicenceSector>& b);
// A stand-in CD-ROM engine: a PS-X EXE header and the loader's file names.
std::vector<uint8_t> cdEngine();
const uint8_t* rawSector(const std::vector<uint8_t>& bin, uint32_t lba);
}  // namespace disctest

// ---- Unity project import ----

namespace unitytest {
namespace fs = std::filesystem;

const fs::path kMini = fs::path(SPLASHEDIT_SOURCE_DIR) / "tests" / "fixtures" / "unity-mini";

std::vector<std::string> names(const std::vector<splash::Object>& objs);
const splash::Object* findObj(const std::vector<splash::Object>& objs, const std::string& name);
bool hasItem(const splash::unity::ImportReport& r, splash::unity::ReportItem::Kind k, const std::string& object,
             const std::string& part);
splash::Scene mini(splash::unity::ImportReport& r, const char* out);
}  // namespace unitytest
