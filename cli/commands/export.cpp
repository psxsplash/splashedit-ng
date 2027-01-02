#include <bit>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <exception>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <random>
#include <stdexcept>
#include <string>
#include <vector>

#include "audio.hh"
#include "blocks.hh"
#include "budget.hh"
#include "cli/common.h"
#include "cli/parser.h"
#include "commands.h"
#include "disc.hh"
#include "font.hh"
#include "gpu_raster.hh"
#include "gpudump.hh"
#include "import.hh"
#include "licencesim.hh"
#include "licencetmd.hh"
#include "luacompile.hh"
#include "player.hh"
#include "project_file.hh"
#include "splashpack.hh"
#include "texture.hh"
#include "unity_import.hh"
#include "webexport.hh"

namespace fs = std::filesystem;

namespace cli {

// Object names from a splashpack's name table (header: object count at 6,
// name table offset at 60).
static std::vector<std::string> readNameTable(const std::string& path) {
    std::ifstream in(path, std::ios::binary);
    std::vector<unsigned char> d((std::istreambuf_iterator<char>(in)), {});
    if (d.size() < 144 || d[0] != 'S' || d[1] != 'P') throw std::runtime_error(path + ": not a splashpack");
    unsigned count = d[6] | (d[7] << 8);
    size_t p = d[60] | (d[61] << 8) | (d[62] << 16) | (size_t(d[63]) << 24);
    std::vector<std::string> names;
    for (unsigned i = 0; i < count && p < d.size(); i++) {
        unsigned n = d[p];
        names.emplace_back(reinterpret_cast<const char*>(&d[p + 1]), n);
        p += n + 2;
    }
    return names;
}

int cmdExport(int argc, char** argv) {
    Parser p("export",
             "Exports a scene to a splashpack. Writes .vram and .spu next to it, and .loading when the "
             "scene has a loading canvas.");
    args::Positional<std::string> sceneArg(p.args, "scene", "the scene file");
    args::ValueFlag<std::string> outArg(p.args, "out.splashpack", "the splashpack to write", {'o'});
    args::ValueFlag<std::string> projectArg(p.args, "dir", "the project (default: the directory holding the scene)",
                                            {"project"});
    args::ValueFlag<std::string> orderFromArg(
        p.args, "ref.splashpack", "(parity tests) orders objects like the name table of ref", {"order-from"});
    args::Flag luaBytecodeArg(p.args, "lua-bytecode",
                              "stores Lua scripts compiled (as luac_psx would) instead of as source", {"lua-bytecode"});
    args::Flag luaDebugArg(p.args, "lua-debug",
                           "as --lua-bytecode, keeping line numbers and local names, for Lua breakpoints",
                           {"lua-debug"});
    args::Flag statsArg(p.args, "stats",
                        "prints what the export takes in VRAM, SPU RAM and main RAM, and a texture line per packed "
                        "texture with its VRAM and CLUT position",
                        {"stats"});
    if (const int rc = p.parse(argc, argv); rc >= 0) return rc;
    const std::string scenePath = args::get(sceneArg), outPath = args::get(outArg), project = args::get(projectArg),
                      orderFrom = args::get(orderFromArg);
    const bool luaBytecode = luaBytecodeArg || luaDebugArg, luaDebug = luaDebugArg, stats = statsArg;
    if (scenePath.empty() || outPath.empty()) return usage();
    try {
        splash::Scene scene = splash::loadScene(scenePath);
        fs::path root = project.empty() ? splash::projectRootOf(scenePath) : fs::path(project);
        splash::ExportOptions opt;
        opt.vram = splash::readProjectVram(root);
        if (!orderFrom.empty()) opt.objectOrder = readNameTable(orderFrom);
        opt.luaBytecode = luaBytecode;
        opt.luaDebugInfo = luaDebug;
        // Prefab instances filled in from their files; one that cannot be is an error.
        splash::ExportResult r;
        r.errors = splash::resolvePrefabs(scene, root);
        if (r.ok()) r = splash::exportSplashpack(scene, root, outPath, opt);
        if (r.ok() && !scene.settings.loadingCanvas.empty()) {
            // The loading screen: <out>.loading, psxsplash's scene_<i>.loading.
            splash::ExportResult lr =
                splash::exportLoaderPack(scene, root, fs::path(outPath).replace_extension(".loading"), opt);
            r.errors.insert(r.errors.end(), lr.errors.begin(), lr.errors.end());
            r.warnings.insert(r.warnings.end(), lr.warnings.begin(), lr.warnings.end());
        }
        for (auto& m : r.warnings) std::fprintf(stderr, "warning: %s\n", m.c_str());
        for (auto& m : r.errors) std::fprintf(stderr, "error: %s\n", m.c_str());
        if (stats && r.ok()) {
            // As the editor's meters: the project's songs count.
            r.stats.songs = splash::songSizes(root, splash::readProjectDisc(root).songs);
            const splash::ExportStats& st = r.stats;
            std::printf(
                "splashpack=%zu vram_file=%zu spu_file=%zu framebuffers=%zu atlases=%zu cluts=%zu fonts=%zu "
                "vram=%zu spu_end=%zu triangles=%d\n",
                st.splashpackBytes, st.vramFileBytes, st.spuFileBytes, st.framebufferBytes, st.atlasBytes, st.clutBytes,
                st.fontBytes, st.vramBytes(), st.spuEnd, st.triangles);
            std::printf("ram=%zu ordering_table=%u bump=%u\n", splash::ramBudget(st).used, st.orderingTableSize,
                        st.bumpAllocatorSize);
            std::printf("ram_parts ui=%zu collision=%zu memcard=%zu\n", splash::uiPoolBytes(st),
                        splash::collisionBytes(st), splash::memCardBytes(st));
            if (!st.songs.empty())
                std::printf("songs=%zu spu=%zu ram=%zu spu_used=%zu\n", st.songs.size(), splash::songSpuBytes(st),
                            splash::songRamBytes(st), splash::spuBudget(st).used);
            if (st.particleEmitters)
                std::printf("particles emitters=%d max=%d pool=%u bump=%u\n", st.particleEmitters, st.particleMax,
                            st.particlePoolBytes, st.particleBumpBytes);
            for (const auto& t : st.textures)
                std::printf("texture bpp=%d cutout=%d size=%dx%d vram=%d,%d clut=%d,%d,%d %s\n", t.bitDepth,
                            t.cutout ? 1 : 0, t.width, t.height, t.x, t.y, t.clutX, t.clutY, t.clutLength,
                            t.source.c_str());
            if (st.navWanted)
                std::printf("nav regions=%d cell=%g (asked %g) extent=%gx%g portals=%d\n", st.navRegions,
                            double(st.navCellSize), double(st.navCellSizeAsked), double(st.navExtentX),
                            double(st.navExtentZ), st.navPortals);
            if (!st.walkoffZones.empty()) {
                // mask_edges: walk-off bits in the written regions (platform edges included).
                int maskEdges = 0;
                for (const auto& info : st.navInfo) maskEdges += std::popcount(unsigned(info.walkoffEdges));
                std::printf("walkoff zones=%zu mask_edges=%d\n", st.walkoffZones.size(), maskEdges);
                for (const auto& z : st.walkoffZones) std::printf("walkoff edges=%d %s\n", z.edges, z.object.c_str());
            }
            std::printf("sort views=%d pairs=%zu\n", st.sortViews, st.sortErrors.size());
            for (const auto& e : st.sortErrors)
                std::printf(
                    "sort share=%.4f views=%d crossing=%d edges=%.2f/%.2f eye=%.2f,%.2f,%.2f yaw=%.0f pitch=%.0f '%s' "
                    "over '%s'\n",
                    double(e.share), e.views, e.crossing ? 1 : 0, double(e.behindEdge), double(e.frontEdge),
                    double(e.eye.x), double(e.eye.y), double(e.eye.z), double(e.yaw) * 57.29578,
                    double(e.pitch) * 57.29578, e.behind.c_str(), e.front.c_str());
            for (const auto& a : st.agents) {
                // clips=State:index,... for each state with a clip written, or - for none.
                std::string clips;
                for (int s = 0; s < splash::kAgentStates; s++)
                    if (a.clips[size_t(s)] != 0xFF)
                        clips += (clips.empty() ? "" : ",") + std::string(splash::kAgentStateNames[s]) + ":" +
                                 std::to_string(a.clips[size_t(s)]);
                std::printf("agent object=%d waypoints=%d bytes=%zu clips=%s %s\n", a.gameObject, a.waypoints, a.bytes,
                            clips.empty() ? "-" : clips.c_str(), a.object.c_str());
            }
            {
                int leaves = 0;
                for (const auto& b : st.bvhBoxes) leaves += b.leaf ? 1 : 0;
                std::printf("bvh nodes=%zu leaves=%d depth=%d refs=%u\n", st.bvhBoxes.size(), leaves, st.bvhDepth,
                            st.bvhTriangleRefs);
            }
            if (!st.rooms.empty()) {
                std::printf("rooms=%zu portals=%d catch_all_tris=%d\n", st.rooms.size(), st.roomPortals,
                            st.roomCatchAllTris);
                for (const auto& r : st.rooms)
                    std::printf("room tri_refs=%d cells=%d portals=%d %s\n", r.triRefs, r.cells, r.portals,
                                r.name.c_str());
            }
            if (!st.skins.empty()) {
                size_t total = 0;
                for (const auto& s : st.skins) total += s.bytes;
                std::printf("skins=%zu bytes=%zu\n", st.skins.size(), total);
                for (const auto& s : st.skins) {
                    std::printf("skin bones=%d triangles=%zu clips=%zu bytes=%zu %s\n", s.bones, s.triangles,
                                s.clips.size(), s.bytes, s.object.c_str());
                    for (const auto& c : s.clips)
                        std::printf("skin clip fps=%d frames=%d bytes=%zu loop=%d %s/%s\n", c.fps, c.frames, c.bytes,
                                    c.loop ? 1 : 0, s.object.c_str(), c.name.c_str());
                }
            }
            if (!st.spriteSheets.empty()) {
                std::printf("sprites sheets=%zu anims=%d bytes=%zu\n", st.spriteSheets.size(), st.spriteAnims,
                            st.spriteTableBytes);
                for (const auto& s : st.spriteSheets)
                    std::printf("sprite sheet bpp=%d cell=%dx%d grid=%dx%d anims=%d %s\n", s.bitDepth, s.cellW, s.cellH,
                                s.cols, s.rows, s.anims, s.name.c_str());
            }
            if (st.tilemap.bytes)
                std::printf("tilemap %dx%d tile=%dx%d sheet=%d objects=%d bytes=%zu\n", st.tilemap.width,
                            st.tilemap.height, st.tilemap.tileW, st.tilemap.tileH, st.tilemap.sheet, st.tilemap.objects,
                            st.tilemap.bytes);
            for (const auto& im : st.uiImages)
                std::printf("ui %s sheet=%s cell=%d %s/%s\n", im.triangle ? "triangle" : "image",
                            im.sheet.empty() ? "-" : im.sheet.c_str(), im.cell, im.canvas.c_str(), im.element.c_str());
            if (st.streamRegions)
                std::printf(
                    "stream regions=%d objects=%d split=%d slots=%d (wanted %d) slot_bytes=%u pool=%zu "
                    "streamed_tri_bytes=%zu table=%zu geo=%zu ram_saved=%lld load_radius=%d region_size=%lld\n",
                    st.streamRegions, st.streamedObjects, st.streamSplitObjects, st.streamSlots, st.streamSlotsWanted,
                    st.streamSlotBytes, st.streamPoolBytes(), st.streamedTriBytes, st.streamTableBytes, st.geoFileBytes,
                    st.streamRamSaved(), st.streamLoadRadius, (long long)st.streamRegionSize);
        }
        return r.ok() ? 0 : 1;
    } catch (const std::exception& e) {
        std::fprintf(stderr, "error: %s\n", e.what());
        return 1;
    }
}

}  // namespace cli
