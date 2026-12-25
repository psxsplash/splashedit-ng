#include <cstdio>
#include <exception>

#include "common.h"

namespace cli {

int usage() {
    std::fprintf(stderr,
                 "usage: splashpack-cli export <scene> -o <out.splashpack> [--project <dir>] [--order-from <ref.splashpack>]\n"
                 "                              [--lua-bytecode | --lua-debug] [--stats]\n"
                 "  --project defaults to the folder holding the scene file, or the one above it (four levels up at\n"
                 "    most) that has a project file\n"
                 "  writes .vram and .spu next to <out>, and .loading when the scene has a loading canvas\n"
                 "  --lua-bytecode stores Lua scripts compiled (as luac_psx would) instead of as source\n"
                 "  --lua-debug does the same keeping line numbers and local names, for Lua breakpoints\n"
                 "  --order-from (parity tests) orders objects like the name table of ref\n"                 "  --stats prints what the export takes in VRAM, SPU RAM and main RAM,\n"
                 "    and a texture line per packed texture with its VRAM and CLUT position\n"
                 "usage: splashpack-cli texstats <image> [--bpp 4|8|16] [--cutout] [--out <decoded.png>]\n"
                 "  converts one image the way export does and prints its error against the source\n"
                 "usage: splashpack-cli audio <in.wav|aif|mp3|ogg|flac> -o <out.adpcm> [--rate <hz>] [--loop] [--trim]\n"
                 "    [--pcm <src.wav>] [--decoded <out.wav>]\n"
                 "  encodes one clip the way export does and prints its SNR against the source;\n"
                 "  --pcm writes the 16-bit mono WAV the encoder starts from, before resampling\n"
                 "usage: splashpack-cli import <model.glb|model.gltf|model.fbx|model.obj|model.blend> --project <dir>\n"
                 "    [--scale <f>] [--up file|y|z] [--normals import|recompute] [--smoothing <deg>] [--merge]\n"
                 "    [--triangles <n>] [--bake-lost]\n"
                 "  writes models/<name>.mesh and its textures into the project, as the editor does;\n"
                 "  the settings start from <model>.import.json beside the model when there is one;\n"
                 "  --bake-lost shades the textures with the detail simplifying to --triangles removed\n"
                 "usage: splashpack-cli import-clips <file> --project <dir> --model <models/name.ext>\n"
                 "  writes the file's animations for the skeleton of models/<name>.mesh, by joint name and with\n"
                 "  the model's import settings, into models/<name>/clips/<file>/, as the editor's Add clips does\n"
                 "usage: splashpack-cli import-unity <unityProject> <destDir> [--scenes Name1,Name2,...]\n"
                 "    [--cd-track N=<audio file>]... [--bake-detail]\n"
                 "  makes a new project in <destDir> (new or empty) from the scenes of a Unity SplashEdit\n"
                 "  project, in the order given (default: every scene with a PSXSceneExporter, in Build\n"
                 "  Settings order, then by name); prints what it did not bring over and a summary line,\n"
                 "  and writes the same report to <destDir>/import-report.txt\n"
                 "  --cd-track gives CD music track N (2 and up, no gaps; Audio.PlayCDDA(N) plays it): Unity\n"
                 "    keeps that list in its editor preferences, not in the project; the files are copied\n"
                 "    into <destDir>/music and listed in the project file\n"
                 "  --bake-detail bakes each material's _BumpMap and _OcclusionMap into its texture\n"
                 "usage: splashpack-cli project-file <dir>\n"
                 "  gives the project in <dir> a project file, <dir's name>.psxsplashproj, holding what its\n"
                 "  scenes.list, disc.json, vram.json and player.json say, and removes those; every command\n"
                 "  that names one of those files reads the project file instead when there is one\n"
                 "usage: splashpack-cli resave <in.scene|in.mesh> <out>\n"
                 "  loads and saves a scene or mesh file\n"
                 "usage: splashpack-cli luac <in.lua> -o <out.luac> [--debug]\n"
                 "  compiles one Lua file to PS1 bytecode, as --lua-bytecode does (--debug: as --lua-debug does)\n"
                 "usage: splashpack-cli blocks <in.blocks>\n"
                 "  prints the Lua a block script exports as\n"
                 "usage: splashpack-cli build <scene>... -o <dir> [--project <dir>] [--lua-bytecode]\n"
                 "  exports the scenes as one build, <dir>/scene_<i>.{splashpack,vram,spu,loading}, the files\n"
                 "  psxsplash's PCdrv loader opens (the game boots in scene 0), and <dir>/psxsplash.bin, the\n"
                 "  same files as the image psxsplash's archive loader reads over PCdrv, as Play does: scene 0\n"
                 "  carries the largest ordering table and bump allocator of the build, since psxsplash\n"
                 "  allocates them once, from scene 0, and prints a render buffers line when it raised them; Lua is always stored\n"
                 "  compiled, as Play stores it (the bundled engines have no Lua compiler), so --lua-bytecode\n"
                 "  changes nothing here\n"
                 "usage: splashpack-cli disc <scene>... --engine <psxsplash.ps-exe> -o <out.bin> [--project <dir>]\n"
                 "    [--licence <file|psxsplash|none>] [--volume <name>] [--track <audio file>]...\n"
                 "    [--movie <str file>]... [--song <xm file>]... [--single-speed] [--archive]\n"
                 "  builds a bootable disc image (.bin + .cue) of the scenes, numbered in the order given\n"
                 "  (the game starts in the first); the engine is a LOADER=cdrom build\n"
                 "  --archive writes the scenes' files into one LZ4 archive at LBA 23 instead, for a\n"
                 "    LOADER=archive engine (the same image runs over PCdrv as psxsplash.bin)\n"
                 "  with --project, the volume, licence and music tracks come from its project file (or disc.json);\n"
                 "    the options override it\n"
                 "  --licence writes sectors 0-15 from a licence file (12 or 16 sectors of 2336, 2352 or\n"
                 "    2048 bytes), the built-in psxsplash one (the default), or none; in the project a\n"
                 "    relative licence path is relative to the project; in pcsx-redux, Japanese BIOSes and\n"
                 "    the European PSone's (4.4E, 4.5E) stop at the Sony screen for any logo but Sony's,\n"
                 "    the psxsplash one included (not measured on a console)\n"
                 "  --volume names the volume (A-Z, 0-9 and _ kept, upper-cased, 31 at most); the default\n"
                 "    is the first scene's file name\n"
                 "  --track adds a CD-DA music track (WAV, AIFF, MP3, Ogg Vorbis or FLAC; relative to the\n"
                 "    working directory), tracks 2 and up in the order given (Audio.PlayCDDA(2) plays the\n"
                 "    first); any --track replaces the project's list\n"
                 "  --movie adds a movie (2336, 2352 or 2048-byte sectors) as MOVIES/<NAME>.STR, which\n"
                 "    Movie.Play(\"NAME\") plays, or its subtitles (.srt) as MOVIES/<NAME>.SRT, shown over it;\n"
                 "    any --movie replaces the project's list\n"
                 "  --song adds a FastTracker 2 or ProTracker module, which Music.Play(\"NAME\") plays; any\n"
                 "    --song replaces the project's list\n"
                 "  --single-speed has the engine read the whole disc at single speed, for burned discs\n"
                 "    (a laser can read a CD-R perfectly at single and badly at double); scenes load half\n"
                 "    as fast, and movies want encoding for single speed and Movie.Play(name, {speed = 1})\n"
                 "usage: splashpack-cli player <scene>... --engine <psxsplash.ps-exe> --redux <pcsx-redux> -o <dir>\n"
                 "    [--title <name>] [--project <dir>]\n"
                 "  writes a standalone player to hand out: <dir>/game holds the disc image (built as disc\n"
                 "  does, its settings from --project), <dir>/redux a copy of the pcsx-redux install (the folder\n"
                 "  of a .exe, the .app, the AppDir of an AppRun, or an AppImage on its own), <dir>/config its\n"
                 "  settings, and <title>.bat, .command or .sh starts the game in pcsx-redux's kiosk mode; the\n"
                 "  player runs on the system that pcsx-redux is for; --title (default the first scene's file\n"
                 "  name) names the launcher and the disc; <dir> must be empty, missing or a player export\n"
                 "usage: splashpack-cli web <scene>... --engine <psxsplash.ps-exe> --redux-web <dir> -o <dir>\n"
                 "    [--title <name>] [--project <dir>]\n"
                 "  writes the game for a web host: <dir>/game holds the disc image (built as player does),\n"
                 "  beside the files of the pcsx-redux web build in --redux-web (pcsx-redux.js, .wasm, .data,\n"
                 "  enable-threads.js) and an index.html that plays it in the browser; --title (default the\n"
                 "  first scene's file name) names the page and the disc; <dir> must be empty, missing or a\n"
                 "  web export\n"
                 "  --link instead: no --redux-web, and index.html sends the browser to the pcsx-redux build\n"
                 "  at https://tools.psx.dev/redux/ with the address of the disc in <dir>/game, so the host\n"
                 "  has to send Access-Control-Allow-Origin (GitHub Pages does)\n"
                 "usage: splashpack-cli licence --out <file> [--tmd <file>] [--top <text>] [--bottom <text>]\n"
                 "    [--from <file|psxsplash>] [--region japan|america|europe]\n"
                 "  builds a 12-sector licence file (28032 bytes, for --licence) from a TMD logo (flat\n"
                 "    triangles, at most 14336 bytes) and two text lines (at most 32 printable ASCII\n"
                 "    bytes each; the bottom one 38 for america and europe); what is not given comes\n"
                 "    from the --from licence (default psxsplash); --region picks the sector layout\n"
                 "    (default japan)\n"
                 "  --model <file> instead of --tmd: a model (glTF, FBX, OBJ, .blend) turned into the logo, flat\n"
                 "    triangles in the stock logo's box, simplified when it does not fit; --logo-size <percent>\n"
                 "    (10..200, default 100) scales it; --tmd-out <file> writes the logo TMD used\n"
                 "  --preview-sim <out.png> [--fonts <dir>] instead renders the --from licence's boot screen\n"
                 "    in software (640x480; --fonts: Inter's directory, else no text; --region: the console)\n"
                 "usage: splashpack-cli font <font.ttf> --size <px> [--grey] -o <sheet.png>\n"
                 "       splashpack-cli font <bitmap.png> --cell <w>x<h> [--grey] -o <sheet.png>\n"
                 "  builds one UI font sheet the way export does (--grey: greyLevels) and prints its cell size and height\n"
                 "usage: splashpack-cli gpudump <capture.gpd> [--vram <out.raw>] [--owner <out.raw>] [--list] [--redux]\n"
                 "                              [--names <scene.splashpack>]\n"
                 "  replays a GPU dump in the frame debugger's rasterizer and prints its packet, command and\n"
                 "  primitive counts; --vram writes the final 1024x512 VRAM (16-bit little endian),\n"
                 "  --owner the command index that last wrote each pixel (32-bit), --list prints one line per\n"
                 "  drawing command, --redux renders as pcsx-redux's software GPU does (no dithering, textured\n"
                 "  gouraud shaded a pixel pair at a time) instead of as psx-spx describes the hardware;\n"
                 "  --list shows psxsplash capture tags (object, triangle, OT slot), --names takes the object\n"
                 "  names from the pack the captured scene was exported to\n");
    return 2;
}

void printRaised(const splash::ExportStats& st) {
    if (!st.renderBuffersRaised()) return;
    std::printf("render buffers: scene 0 raised to ordering_table=%u bump=%u (alone %u, %u): psxsplash allocates them "
                "once, from scene 0, so it carries the largest of the build\n",
                st.orderingTableSize, st.bumpAllocatorSize, st.ownOrderingTableSize, st.ownBumpAllocatorSize);
}

bool loadScenes(const std::vector<std::string>& paths, std::vector<splash::Scene>& scenes, std::vector<std::string>& names) {
    namespace fs = std::filesystem;
    for (const std::string& path : paths) {
        try {
            scenes.push_back(splash::loadScene(path));
            names.push_back(fs::path(path).stem().string());
        } catch (const std::exception& e) {
            std::fprintf(stderr, "error: %s: %s\n", path.c_str(), e.what());
            return false;
        }
    }
    return true;
}

}  // namespace cli
