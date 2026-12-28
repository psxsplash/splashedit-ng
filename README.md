# SplashEdit NG

Standalone scene editor for [psxsplash](https://github.com/psxsplash/psxsplash), replacing the Unity-based SplashEdit. Plan and design decisions: psxsplash/splashedit#48.

## Download

[Nightly build](https://github.com/psxsplash/splashedit-ng/releases/tag/nightly), rebuilt from every push to `main`: one archive per OS with the editor, the psxsplash engine and pcsx-redux. Per-OS notes are on the release page.

`engine/` holds psxsplash.ps-exe, which Play and Run on hardware boot, psxsplash-cdrom.ps-exe for disc images, and builds with on-screen debug overlays: Build > Performance Overlay (FPS counter, heap bar and profiler) and Room Debug Overlay (room wireframe) make Play and Run on hardware boot psxsplash-perf, psxsplash-rooms or psxsplash-perf-rooms instead. Disc images always get the plain CD-ROM build. Each also comes as a -nologo build (psxsplash-nologo.ps-exe, psxsplash-cdrom-nologo.ps-exe, ...) without the psxsplash boot logo and jingle: turn off Build > Boot Logo in Test Runs to have Play and Run on hardware boot those, and set Boot logo to off in the Disc section of the inspector's Project settings tab to put psxsplash-cdrom-nologo on the disc. A psxsplash build you point at by hand with no -nologo build beside it boots with the logo, and the build report says so.

A disc image carries the psxsplash licence, with psxsplash's own boot logo, unless Licence in the Disc section says otherwise. In pcsx-redux it boots on the American BIOSes and most European ones, and stops at the Sony screen on the Japanese ones and the European PSone's (4.4E and 4.5E), which refuse a logo that is not Sony's. This has not been measured on a console.

Build > Export Standalone Player... writes a folder to zip and hand out to people who have never opened a disc image: the game's disc image in `game/`, a copy of the pcsx-redux that Play uses in `redux/`, its settings in `config/`, and a launcher at the top (`<Title>.exe` on Windows, wearing the memory card icon's first frame, `.command` on macOS, `.sh` on Linux) that starts the game full-window in pcsx-redux's kiosk mode, no menus and no BIOS needed. The folder runs on the system the editor runs on, since that is the only pcsx-redux it holds; make the Windows player on Windows and so on. The command line does the same with `splashpack-cli player`.

Build > Export for the Web... writes a folder to put on any static web host (GitHub Pages, your own server) that plays the game in the browser: the disc image in `game/`, the files of a pcsx-redux web (WebAssembly) build, and an `index.html` that starts the game full-window in kiosk mode with no clicks. Set the web build's folder (it holds `pcsx-redux.js`, `.wasm`, `.data` and `enable-threads.js`) in Build > Tools, or with `SPLASHEDIT_REDUX_WEB`. The page needs a web server, over https or from localhost; opened as a file it does not start. The command line does the same with `splashpack-cli web --redux-web <dir>`.

Build > Export Web Link... writes a smaller folder with no emulator in it: the disc image in `game/` and an `index.html` that sends the browser to the latest pcsx-redux at https://tools.psx.dev/redux/, which loads the disc from where the page is. That is a request from another site, so the host has to send `Access-Control-Allow-Origin` (GitHub Pages does). It has to be a public host serving over https: browsers block the https pcsx-redux site from reading a disc on your own computer or network, or over plain http, so the page says so instead of starting there. The command line: `splashpack-cli web --link`.

## Building

Needs CMake 3.24+, a C++20 compiler, SDL3 and FreeType. pcsx-redux/support and zlib are git submodules under `third_party/` (clone with `--recursive`, or run `git submodule update --init --recursive`); Dear ImGui, stb and the rest are fetched at configure time.

```
cmake -S . -B build -G Ninja
cmake --build build
./build/splashedit
```

clangd works once CMake has run: it finds `build/compile_commands.json` by itself. One header, `licences.inc`, comes with the first build. The Visual Studio generators don't write that file, so on Windows run the commands above in a Developer PowerShell for VS, with `-G Ninja`. Visual Studio itself needs none of this.

`--screenshot out.png [--size 1600x960] [--mouse x,y] [--clean] [--no-overlays] [--no-cull] [--wireframe]` renders a few frames and writes a PNG (`--no-overlays` hides the scene view's trigger, interact and nav overlays; `--no-cull` draws both sides of every triangle, `--wireframe` draws meshes as edges), which also works headless under `xvfb-run`. Screenshots skip the startup splash; `--splash` shows it (silent), `--frames N` picks the moment.

The UI follows the monitor's scale setting (e.g. 150% on Windows or X11) and rescales when the window moves to another monitor. `--ui-scale N` (or the `SPLASHEDIT_UI_SCALE` environment variable; the flag wins) sets it instead, N from 0.5 to 4. Without `--size` the window opens that much larger, within the screen; `--size` is always in window coordinates. Scripted `--click`, `--drag`, `--mouse`, `--hittest` and friends take UI coordinates, so a script works at any scale.

Fonts: Inter (SIL OFL 1.1) and Lucide (ISC), licences in `assets/fonts`.

Third-party licences: Help > Third-Party Licences (and the Licences button of About) shows each dependency's own licence text, and the build writes the same texts to `build/generated/THIRD_PARTY_LICENSES.txt`, which the release archives ship beside the editor. Both are generated at build time from the table in `cmake/licences_list.cmake`, which reads each licence file from the dependency's source at its pinned revision (or a verbatim copy under `third_party/licences/` where there is none to read). A new dependency (a `FetchContent_Declare`, a git submodule, a compiled piece of `support`, a bundled font) needs an entry there, or the configure fails and names it.

## Branding

`assets/brand` holds the psxsplash logo, icon and "made with" badges, copied from psxsplash/brand where `tools/build_brand.py` generates them. Use these for the window icon, splash/about screens and anything the exporter shows the user; don't draw new logos here. To change the branding, change the generator in psxsplash/brand and copy the output back. The old splat with the PlayStation logo must not be used anywhere.

- `icon.svg`, `icon-*.png`: window and app icon
- `logo.svg` (light backgrounds), `logo-dark.svg`/`logo-dark.png` (dark UI), `logo-mono.svg` (one colour)
- `made-with.svg`, `made-with-square.svg`: badges for exported games
- `bootscreen.svg`: 320x240 reference for the in-engine splash
- `boot-jingle.wav`, `bootlogo-hires.png`: the boot logo's jingle and its pieces at 8x the PS1 screen, for the editor's startup splash. `bootlogo-hires.png` and `src/ui/bootlogo_hires.hh` come from brand `tools/build_bootlogo_hires.py`, which cuts the same pieces as the engine's `build_bootlogo.py`

Colours: `#ff3b3b #ffb400 #2ecc40 #1e90ff #b145ff #ff4fa3`, ink `#16122b`.
