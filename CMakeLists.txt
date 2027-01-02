cmake_minimum_required(VERSION 3.24)
project(splashedit-ng LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
# For clangd, which looks for it in build/. The Visual Studio generators ignore this.
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

# MSVC's default COFF section limit is too small for src/main_screen/main_screen.cpp
# and editor_tests.cpp in a Debug build (error C1128).
if(MSVC)
    add_compile_options(/bigobj)
endif()

include(FetchContent)
FetchContent_Declare(imgui
    GIT_REPOSITORY https://github.com/ocornut/imgui.git
    GIT_TAG v1.92.9b-docking
    GIT_SHALLOW TRUE)
FetchContent_Declare(stb
    GIT_REPOSITORY https://github.com/nothings/stb.git
    GIT_TAG 2c980bb59875b0d32144a71867fbdebb2f77cd20)
FetchContent_Declare(nlohmann_json
    GIT_REPOSITORY https://github.com/nlohmann/json.git
    GIT_TAG v3.12.0
    GIT_SHALLOW TRUE)
# Recast only (not Detour, DebugUtils or the demo). SOURCE_SUBDIR names a
# directory without a CMakeLists.txt so this just fetches; core/CMakeLists.txt
# builds the sources. Pinned to the upstream commit (#796) that the DotRecast
# build used by SplashEdit 2.4.0 was last synced to.
FetchContent_Declare(recastnavigation
    GIT_REPOSITORY https://github.com/recastnavigation/recastnavigation.git
    GIT_TAG 9f4ce64458dfae86e1239c525ddc219c4e9e06f1
    SOURCE_SUBDIR Recast/Source)
# psxlua, the Lua 5.2 fork the engine runs, for the host-side compiler.
# Fetch only (src has no CMakeLists.txt); core/CMakeLists.txt builds it.
# Pin to the commit psxsplash's nugget uses.
FetchContent_Declare(psxlua
    GIT_REPOSITORY https://github.com/rixnobis/psxlua.git
    GIT_TAG d5b6cedab129db2e3b3fe40fec479531f3726b08
    SOURCE_SUBDIR src)
# dr_wav and friends read WAV, MP3 and FLAC.
FetchContent_Declare(dr_libs
    GIT_REPOSITORY https://github.com/mackron/dr_libs.git
    GIT_TAG dfe8377631000664666519fdb83da193fd8037f4
    SOURCE_SUBDIR none)
# cgltf reads glTF 2.0 for model import.
FetchContent_Declare(cgltf
    GIT_REPOSITORY https://github.com/jkuhlmann/cgltf.git
    GIT_TAG 360db1a95480fe102ae9c69b27c5d101167ff5ba
    SOURCE_SUBDIR none)
# ufbx reads FBX and OBJ (with MTL) for model import.
FetchContent_Declare(ufbx
    GIT_REPOSITORY https://github.com/ufbx/ufbx.git
    GIT_TAG 26a482ae66871d7de36eb722aa060bce95bce274
    SOURCE_SUBDIR none)
# meshoptimizer simplifies imported models to a triangle target (core/simplify.cpp).
FetchContent_Declare(meshoptimizer
    GIT_REPOSITORY https://github.com/zeux/meshoptimizer.git
    GIT_TAG 9e1f07b159d3cb777f1c67ed31fc11fd117986f4)  # v1.3
set(MESHOPT_INSTALL OFF CACHE BOOL "" FORCE)
# LZ4 (BSD) compresses the entries of an archive disc (core/disc/archive.cpp). Fetch
# only; core/CMakeLists.txt builds lib/lz4.c and lib/lz4hc.c.
FetchContent_Declare(lz4
    GIT_REPOSITORY https://github.com/lz4/lz4.git
    GIT_TAG v1.10.0
    GIT_SHALLOW TRUE
    SOURCE_SUBDIR none)
# args (header-only) reads splashpack-cli's command line. Fetch only; cli/CMakeLists.txt
# puts args.hxx on splashpack-cli's include path.
FetchContent_Declare(args
    GIT_REPOSITORY https://github.com/Taywee/args.git
    GIT_TAG 6.6.1
    GIT_SHALLOW TRUE
    SOURCE_SUBDIR none)
# GoogleTest runs editor_tests, one CTest entry per case.
FetchContent_Declare(googletest
    GIT_REPOSITORY https://github.com/google/googletest.git
    GIT_TAG v1.18.0
    GIT_SHALLOW TRUE)
set(gtest_force_shared_crt ON CACHE BOOL "" FORCE)
set(BUILD_GMOCK OFF CACHE BOOL "" FORCE)
set(INSTALL_GTEST OFF CACHE BOOL "" FORCE)
# imgui is only built by the editor but fetched here, with the rest, so that the
# licence table below can read its LICENSE.txt whether or not the editor is built.
FetchContent_MakeAvailable(imgui stb nlohmann_json recastnavigation psxlua dr_libs cgltf ufbx meshoptimizer lz4 args googletest)

# Third-party licences: the entry table, the check that every dependency has one,
# and licences.inc / THIRD_PARTY_LICENSES.txt generated at build time.
include(cmake/licences.cmake)

option(SPLASHEDIT_BUILD_EDITOR "Build the editor (needs SDL3, FreeType, OpenGL)" ON)

add_subdirectory(third_party)
add_subdirectory(core)
add_subdirectory(cli)

# Regenerates examples/courtyard (meshes, crate texture, scene). Not built by
# default: `cmake --build build --target make_example && ./build/make_example`.
add_executable(make_example EXCLUDE_FROM_ALL tools/make_example.cpp)
target_link_libraries(make_example PRIVATE splashcore)
target_compile_definitions(make_example PRIVATE SPLASHEDIT_EXAMPLE_DIR="${CMAKE_CURRENT_SOURCE_DIR}/examples/courtyard")
if(MSVC)
    target_compile_options(make_example PRIVATE /W4)
else()
    target_compile_options(make_example PRIVATE -Wall -Wextra)
endif()

# Regenerates the new-project templates (templates/first-person, templates/third-person).
# Not built by default: `cmake --build build --target make_templates && ./build/make_templates`.
add_executable(make_templates EXCLUDE_FROM_ALL tools/make_templates.cpp)
target_link_libraries(make_templates PRIVATE splashcore)
target_compile_definitions(make_templates PRIVATE SPLASHEDIT_TEMPLATE_DIR="${CMAKE_CURRENT_SOURCE_DIR}/templates")
if(MSVC)
    target_compile_options(make_templates PRIVATE /W4 /utf-8)
else()
    target_compile_options(make_templates PRIVATE -Wall -Wextra)
endif()

# The Windows standalone player's <title>.exe (core/player.hh kLauncherStub),
# shipped beside splashedit.exe.
if(WIN32)
    set(SPLASHEDIT_ICON "${CMAKE_CURRENT_SOURCE_DIR}/assets/brand/icon.ico")
    configure_file(tools/player_launcher/launcher.rc.in ${CMAKE_CURRENT_BINARY_DIR}/player_launcher.rc @ONLY)
    add_executable(splashedit-player-launcher WIN32 tools/player_launcher/launcher.c ${CMAKE_CURRENT_BINARY_DIR}/player_launcher.rc)
    target_link_libraries(splashedit-player-launcher PRIVATE kernel32 user32)
    if(MINGW)
        target_link_options(splashedit-player-launcher PRIVATE -municode)
    endif()
    if(MSVC)
        # The player folder has no MSVC runtime beside it: the static one.
        set_target_properties(splashedit-player-launcher PROPERTIES MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
        target_compile_options(splashedit-player-launcher PRIVATE /W4)
    else()
        target_compile_options(splashedit-player-launcher PRIVATE -Wall -Wextra)
    endif()
endif()

# The editor's document model (history, picking): no SDL or GL, so it builds
# and tests headless, also with SPLASHEDIT_BUILD_EDITOR off.
add_library(splasheditdoc STATIC
    src/editor/asset_browser/apply.cpp
    src/editor/asset_browser/common.cpp
    src/editor/asset_browser/index.cpp
    src/editor/asset_browser/plan.cpp
    src/editor/asset_browser/references.cpp
    src/editor/asset_fields.cpp
    src/editor/blocks/edit_layout.cpp
    src/editor/blocks/edit_model.cpp
    src/editor/blocks/edit_ops.cpp
    src/editor/blocks/edit_variables.cpp
    src/editor/catalog.cpp
    src/editor/tree_filter.cpp
    src/editor/memcard.cpp
    src/editor/strings_edit.cpp
    src/editor/document/core.cpp
    src/editor/document/edit.cpp
    src/editor/document/prefab.cpp
    src/editor/document/tree.cpp
    src/editor/pick.cpp
    src/editor/gizmo.cpp
    src/editor/live_export.cpp
    src/editor/build_features.cpp
    src/editor/song_sizes.cpp
    src/editor/meter_fixes.cpp
    src/editor/lod_edit.cpp
    src/editor/pivot.cpp
    src/editor/mesh_bounds.cpp
    src/editor/player_view.cpp
    src/editor/lua_editor/api.cpp
    src/editor/lua_editor/buffer.cpp
    src/editor/lua_editor/common.cpp
    src/editor/lua_editor/completion.cpp
    src/editor/lua_editor/find.cpp
    src/editor/lua_editor/script.cpp
    src/editor/lua_editor/syntax.cpp
    src/editor/play/build.cpp
    src/editor/play/engine.cpp
    src/editor/play/tools.cpp
    src/editor/panel_window.cpp
    src/editor/host_input.cpp
    src/editor/luadebug.cpp
    src/editor/livestate.cpp
    src/editor/perfmap.cpp
    src/editor/linkplay.cpp
    src/editor/relay/hub.cpp
    src/editor/relay/server.cpp
    src/editor/relay/wire.cpp
    src/editor/model_import.cpp
    src/editor/project/assets.cpp
    src/editor/project/models.cpp
    src/editor/project/reimport.cpp
    src/editor/project/scenes.cpp
    src/editor/project/settings.cpp
    src/editor/project/watcher.cpp
    src/editor/jumplist.cpp
    src/editor/file_swaps.cpp
    src/editor/skin_clips.cpp
    src/editor/serial.cpp
    src/editor/sprites.cpp
    src/editor/terrain_edit.cpp
    src/editor/tilemap.cpp
    src/editor/timeline/common.cpp
    src/editor/timeline/edit.cpp
    src/editor/timeline/rename.cpp
    src/editor/timeline/sample.cpp
    src/editor/hardware.cpp
    src/editor/log_view.cpp
    src/editor/psxmon.cpp
    src/editor/texture_preview.cpp
    src/editor/tv_preview.cpp
    src/editor/frame_rate.cpp
    src/editor/licences.cpp
    src/editor/palette_edit.cpp
    src/editor/texture_settings.cpp
    src/editor/unirom.cpp
    src/editor/ui_canvas/common.cpp
    src/editor/ui_canvas/edit.cpp
    src/editor/ui_canvas/fonts.cpp
    src/editor/ui_canvas/layout.cpp
    src/editor/ui_canvas/problems.cpp
    src/editor/ui_canvas/render.cpp
    src/editor/vertex_ao.cpp
    src/editor/vertex_paint.cpp)
target_include_directories(splasheditdoc PUBLIC src)
# src/editor/psxsplash.d.lua (tools/gen_lua_api.py) goes into the editor as
# bytes for "Set up external editor (VS Code)"; a change to it reconfigures.
set(LUADEFS_SRC ${CMAKE_CURRENT_SOURCE_DIR}/src/editor/psxsplash.d.lua)
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS ${LUADEFS_SRC})
file(READ ${LUADEFS_SRC} LUADEFS_HEX HEX)
string(REGEX REPLACE "([0-9a-f][0-9a-f])" "0x\\1," LUADEFS_BYTES "${LUADEFS_HEX}")
string(REGEX REPLACE "((0x..,)(0x..,)(0x..,)(0x..,)(0x..,)(0x..,)(0x..,)(0x..,)(0x..,)(0x..,)(0x..,)(0x..,)(0x..,)(0x..,)(0x..,)(0x..,))" "\\1\n"
       LUADEFS_BYTES "${LUADEFS_BYTES}")
file(WRITE ${CMAKE_CURRENT_BINARY_DIR}/generated/psxsplash_d_lua.inc.new "${LUADEFS_BYTES}\n")
configure_file(${CMAKE_CURRENT_BINARY_DIR}/generated/psxsplash_d_lua.inc.new
               ${CMAKE_CURRENT_BINARY_DIR}/generated/psxsplash_d_lua.inc COPYONLY)
target_include_directories(splasheditdoc PRIVATE ${CMAKE_CURRENT_BINARY_DIR}/generated)
add_dependencies(splasheditdoc third_party_licences)
find_package(Threads REQUIRED)
target_link_libraries(splasheditdoc PUBLIC splashcore Threads::Threads)
if(WIN32)
    # ole32/shell32/uuid: the taskbar Jump List (src/editor/jumplist.cpp).
    target_link_libraries(splasheditdoc PUBLIC ws2_32 ole32 shell32 uuid)
endif()
if(MSVC)
    target_compile_options(splasheditdoc PRIVATE /W4 /utf-8)
else()
    target_compile_options(splasheditdoc PRIVATE -Wall -Wextra)
endif()

enable_testing()
# The licence coverage check (cmake/LicenceTable.cmake) must be able to fire: this
# runs it on tables with an entry dropped, emptied or pointing nowhere.
add_test(NAME licence_check COMMAND ${CMAKE_COMMAND} -DROOT=${CMAKE_CURRENT_SOURCE_DIR}
    -DDEPS=${FETCHCONTENT_BASE_DIR} -DTMP=${CMAKE_CURRENT_BINARY_DIR}/licence_check_tmp
    -P ${CMAKE_CURRENT_SOURCE_DIR}/tests/cmake/licence_check_test.cmake)
add_executable(editor_tests
    src/editor/tests/ambient_tests.cpp
    src/editor/tests/asset_browser_tests.cpp
    src/editor/tests/audio_tests.cpp
    src/editor/tests/bake_tests.cpp
    src/editor/tests/blocks_2_tests.cpp
    src/editor/tests/blocks_tests.cpp
    src/editor/tests/decal_tests.cpp
    src/editor/tests/banks_tests.cpp
    src/editor/tests/component_clip_tests.cpp
    src/editor/tests/disc_2_tests.cpp
    src/editor/tests/disc_load_tests.cpp
    src/editor/tests/disc_tests.cpp
    src/editor/tests/document_2_tests.cpp
    src/editor/tests/document_tests.cpp
    src/editor/tests/engine_info_tests.cpp
    src/editor/tests/export_2_tests.cpp
    src/editor/tests/export_tests.cpp
    src/editor/tests/facing_tests.cpp
    src/editor/tests/fixed_camera_tests.cpp
    src/editor/tests/font_tests.cpp
    src/editor/tests/game_view_tests.cpp
    src/editor/tests/gizmo_tests.cpp
    src/editor/tests/gpu_2_tests.cpp
    src/editor/tests/gpu_tests.cpp
    src/editor/tests/hardware_tests.cpp
    src/editor/tests/import_outputs_tests.cpp
    src/editor/tests/licences_tests.cpp
    src/editor/tests/livestate_tests.cpp
    src/editor/tests/log_view_tests.cpp
    src/editor/tests/lua_debug_tests.cpp
    src/editor/tests/lua_editor_tests.cpp
    src/editor/tests/materials_tests.cpp
    src/editor/tests/meter_fixes_tests.cpp
    src/editor/tests/model_import_2_tests.cpp
    src/editor/tests/model_import_tests.cpp
    src/editor/tests/model_place_tests.cpp
    src/editor/tests/nav_tests.cpp
    src/editor/tests/panels_tests.cpp
    src/editor/tests/particles_tests.cpp
    src/editor/tests/path_tests.cpp
    src/editor/tests/perfmap_tests.cpp
    src/editor/tests/lod_tests.cpp
    src/editor/tests/pivot_tests.cpp
    src/editor/tests/play_tests.cpp
    src/editor/tests/player_2_tests.cpp
    src/editor/tests/player_tests.cpp
    src/editor/tests/prefab_tests.cpp
    src/editor/tests/player_controls_tests.cpp
    src/editor/tests/project_file_tests.cpp
    src/editor/tests/project_tests.cpp
    src/editor/tests/ram_parts_tests.cpp
    src/editor/tests/relay_2_tests.cpp
    src/editor/tests/relay_tests.cpp
    src/editor/tests/rooms_tests.cpp
    src/editor/tests/scripts_tests.cpp
    src/editor/tests/selection_tests.cpp
    src/editor/tests/tree_filter_tests.cpp
    src/editor/tests/skin_clips_tests.cpp
    src/editor/tests/sortcheck_tests.cpp
    src/editor/tests/spawnpool_tests.cpp
    src/editor/tests/sprites_2_tests.cpp
    src/editor/tests/sprites_tests.cpp
    src/editor/tests/strings_tests.cpp
    src/editor/tests/terrain_tests.cpp
    src/editor/tests/test_helpers.cpp
    src/editor/tests/texture_tests.cpp
    src/editor/tests/tilemap_tests.cpp
    src/editor/tests/timeline_2_tests.cpp
    src/editor/tests/timeline_3_tests.cpp
    src/editor/tests/timeline_tests.cpp
    src/editor/tests/ui_canvas_2_tests.cpp
    src/editor/tests/ui_canvas_tests.cpp
    src/editor/tests/ui_triangle_tests.cpp
    src/editor/tests/unity_import_tests.cpp
    src/editor/tests/compactmesh_tests.cpp
    src/editor/tests/texture_settings_tests.cpp
    src/editor/tests/uv_tile_tests.cpp
    src/editor/tests/vertex_paint_tests.cpp
    src/editor/tests/widgets_tests.cpp
    src/editor/tests/world_tests.cpp)
target_link_libraries(editor_tests PRIVATE splasheditdoc GTest::gtest_main)
target_compile_definitions(editor_tests PRIVATE SPLASHEDIT_SOURCE_DIR="${CMAKE_CURRENT_SOURCE_DIR}"
    EDITOR_TESTS_OUT_DIR="$<TARGET_FILE_DIR:editor_tests>/editor_tests_out")
if(MSVC)
    target_compile_options(editor_tests PRIVATE /W4 /utf-8)
else()
    target_compile_options(editor_tests PRIVATE -Wall -Wextra)
endif()
include(GoogleTest)
gtest_discover_tests(editor_tests TEST_PREFIX "editor_tests." DISCOVERY_TIMEOUT 60)
if(WIN32)
    # The icon test (testPlayerExeIcon) works on a copy of the launcher.
    add_dependencies(editor_tests splashedit-player-launcher)
    target_compile_definitions(editor_tests PRIVATE SPLASHEDIT_PLAYER_LAUNCHER="$<TARGET_FILE:splashedit-player-launcher>")
    # ... and reads its details back (GetFileVersionInfoW).
    target_link_libraries(editor_tests PRIVATE version)
endif()

if(NOT SPLASHEDIT_BUILD_EDITOR)
    return()
endif()

# Use system SDL3 and FreeType when present, otherwise build them, so a
# plain Windows checkout configures without a package manager.
find_package(SDL3 CONFIG QUIET)
if(NOT SDL3_FOUND)
    FetchContent_Declare(SDL3
        GIT_REPOSITORY https://github.com/libsdl-org/SDL.git
        GIT_TAG release-3.4.16
        GIT_SHALLOW TRUE)
    set(SDL_SHARED OFF CACHE BOOL "" FORCE)
    set(SDL_STATIC ON CACHE BOOL "" FORCE)
    set(SDL_TEST_LIBRARY OFF CACHE BOOL "" FORCE)
    FetchContent_MakeAvailable(SDL3)
endif()
find_package(Freetype QUIET)
if(NOT FREETYPE_FOUND)
    FetchContent_Declare(freetype
        GIT_REPOSITORY https://github.com/freetype/freetype.git
        GIT_TAG VER-2-14-3
        GIT_SHALLOW TRUE)
    foreach(dep BZIP2 PNG ZLIB BROTLI HARFBUZZ)
        set(FT_DISABLE_${dep} ON CACHE BOOL "" FORCE)
    endforeach()
    FetchContent_MakeAvailable(freetype)
    add_library(Freetype::Freetype ALIAS freetype)
endif()
find_package(OpenGL REQUIRED)

add_library(imgui STATIC
    ${imgui_SOURCE_DIR}/imgui.cpp
    ${imgui_SOURCE_DIR}/imgui_draw.cpp
    ${imgui_SOURCE_DIR}/imgui_tables.cpp
    ${imgui_SOURCE_DIR}/imgui_widgets.cpp
    ${imgui_SOURCE_DIR}/imgui_demo.cpp
    ${imgui_SOURCE_DIR}/backends/imgui_impl_sdl3.cpp
    ${imgui_SOURCE_DIR}/backends/imgui_impl_opengl3.cpp
    ${imgui_SOURCE_DIR}/misc/freetype/imgui_freetype.cpp)
target_include_directories(imgui PUBLIC ${imgui_SOURCE_DIR} ${imgui_SOURCE_DIR}/backends)
target_compile_definitions(imgui PUBLIC IMGUI_ENABLE_FREETYPE IMGUI_DEFINE_MATH_OPERATORS)
target_link_libraries(imgui PUBLIC SDL3::SDL3 Freetype::Freetype OpenGL::GL)

# Emulator::stop against a process that will not close when asked.
add_executable(emulator_tests src/emulator_tests.cpp src/emulator.cpp)
target_include_directories(emulator_tests PRIVATE src)
target_link_libraries(emulator_tests PRIVATE SDL3::SDL3)
add_test(NAME emulator_tests COMMAND emulator_tests)

add_executable(splashedit
    src/main.cpp
    src/app/window.cpp
    src/app/script.cpp
    src/app/cli_tools.cpp
    src/emulator.cpp
    src/game_view.cpp
    src/gl.cpp
    src/ui/brand.cpp
    src/ui/theme.cpp
    src/ui/splash.cpp
    src/ui/sound_preview.cpp
    src/ui/widgets/basic.cpp
    src/ui/widgets/edit.cpp
    src/ui/widgets/number.cpp
    src/ui/widgets/menus.cpp
    src/ui/widgets/picker.cpp
    src/ui/widgets/misc.cpp
    src/ui/widgets/row_drag.cpp
    src/ui/file_dialog.cpp
    src/ui/texture_image.cpp
    src/viewport/ps1view/mat4.cpp
    src/viewport/ps1view/shaders.cpp
    src/viewport/ps1view/textures.cpp
    src/viewport/ps1view/rebuild.cpp
    src/viewport/ps1view/render.cpp
    src/viewport/ps1view/bake.cpp
    src/viewport/ps1view/bake_full.cpp
    src/viewport/ps1view/camera.cpp
    src/main_screen/main_screen.cpp
    src/main_screen/assets/placement.cpp
    src/main_screen/chrome/title_bar.cpp
    src/main_screen/gizmos/gizmo_move.cpp
    src/main_screen/gizmos/gizmo_rotate_scale.cpp
    src/main_screen/inspector/inspector.cpp
    src/main_screen/inspector/multi_inspector.cpp
    src/main_screen/inspector/scene_inspector.cpp
    src/main_screen/inspector/scene_sections/bvh_nav.cpp
    src/main_screen/inspector/scene_sections/memcard_network_controllers.cpp
    src/main_screen/inspector/scene_sections/script_fog_loading.cpp
    src/main_screen/inspector/sections/agent_path.cpp
    src/main_screen/inspector/sections/camera_particles_decal.cpp
    src/main_screen/inspector/sections/collider_light_script.cpp
    src/main_screen/inspector/sections/in_game.cpp
    src/main_screen/inspector/sections/interact_audio_skin.cpp
    src/main_screen/inspector/sections/levels_of_detail.cpp
    src/main_screen/inspector/sections/mesh.cpp
    src/main_screen/inspector/sections/player_nav_room.cpp
    src/main_screen/inspector/sections/prefab_import.cpp
    src/main_screen/inspector/sections/terrain_walkoff_portal.cpp
    src/main_screen/menus/menu_bar.cpp
    src/main_screen/modals/file_actions.cpp
    src/main_screen/modals/file_pickers.cpp
    src/main_screen/modals/new_project.cpp
    src/main_screen/modals/unity_import.cpp
    src/main_screen/objects/object_commands.cpp
    src/main_screen/panels/consoles.cpp
    src/main_screen/panels/output_panels.cpp
    src/main_screen/panels/status_bar.cpp
    src/main_screen/panels/strings_window.cpp
    src/main_screen/play/play_control.cpp
    src/main_screen/play/play_update.cpp
    src/main_screen/play/perf_map.cpp
    src/main_screen/project_settings/helpers.cpp
    src/main_screen/project_settings/project_files/build_list_vram.cpp
    src/main_screen/project_settings/project_files/banks.cpp
    src/main_screen/inspector/scene_sections/sound_banks.cpp
    src/main_screen/project_settings/project_files/disc.cpp
    src/main_screen/project_settings/project_files/project_file.cpp
    src/main_screen/project_settings/project_files/standalone_player.cpp
    src/main_screen/project_settings/project_settings.cpp
    src/main_screen/scene/scene_look.cpp
    src/main_screen/scene/scene_tree.cpp
    src/main_screen/viewport/game_panel.cpp
    src/main_screen/viewport/overlays.cpp
    src/main_screen/viewport/preview_paint.cpp
    src/main_screen/viewport/ui_overlay.cpp
    src/main_screen/viewport/view_input.cpp
    src/main_screen/viewport/viewport_panel.cpp
    src/main_screen/viewport/viewport_panel_tools.cpp
    src/editor/lua_editor_view/bars.cpp
    src/editor/lua_editor_view/draw.cpp
    src/editor/lua_editor_view/helpers.cpp
    src/editor/lua_editor_view/tabs.cpp
    src/editor/blocks/view_column.cpp
    src/editor/blocks/view_common.cpp
    src/editor/blocks/view_draw.cpp
    src/editor/timeline/view.cpp
    src/editor/timeline/view_common.cpp
    src/editor/timeline/view_header.cpp
    src/editor/timeline/view_lanes.cpp
    src/editor/timeline/view_rows.cpp
    src/editor/about_view.cpp
    src/editor/licences_view.cpp
    src/editor/frame_view.cpp
    src/editor/debugger_view.cpp
    src/editor/asset_browser/view.cpp
    src/editor/asset_browser/view_browse.cpp
    src/editor/asset_browser/view_common.cpp
    src/editor/asset_browser/view_dialogs.cpp
    src/editor/prompt_modal.cpp
    src/editor/ui_canvas/view.cpp
    src/editor/ui_canvas/view_actions.cpp
    src/editor/ui_canvas/view_canvas.cpp
    src/editor/ui_canvas/view_common.cpp
    src/editor/ui_canvas/view_element.cpp
    src/editor/ui_canvas/view_fonts.cpp
    src/editor/ui_canvas/view_multi.cpp
    src/editor/texture_preview/key_row.cpp
    src/editor/texture_preview/palette.cpp
    src/editor/texture_preview/preview.cpp
    src/editor/tilemap_view.cpp)
target_include_directories(splashedit PRIVATE src)
target_include_directories(splashedit SYSTEM PRIVATE ${stb_SOURCE_DIR})
target_link_libraries(splashedit PRIVATE imgui splasheditdoc splashcore)
# The release tag (v*) the source is at, else the commit.
execute_process(COMMAND git describe --tags --match "v*" --always
    WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}
    OUTPUT_VARIABLE SPLASHEDIT_VERSION OUTPUT_STRIP_TRAILING_WHITESPACE ERROR_QUIET)
if(NOT SPLASHEDIT_VERSION)
    set(SPLASHEDIT_VERSION "dev")
endif()
target_compile_definitions(splashedit PRIVATE SPLASHEDIT_ASSET_DIR="${CMAKE_CURRENT_SOURCE_DIR}/assets"
    SPLASHEDIT_EXAMPLE_DIR="${CMAKE_CURRENT_SOURCE_DIR}/examples/courtyard"
    SPLASHEDIT_TEMPLATE_DIR="${CMAKE_CURRENT_SOURCE_DIR}/templates"
    SPLASHEDIT_VERSION="${SPLASHEDIT_VERSION}")
if(WIN32)
    target_compile_definitions(splashedit PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN)
    # No console window: a windowed program. The icon and version details
    # come from the resource script.
    set(SPLASHEDIT_ICON "${CMAKE_CURRENT_SOURCE_DIR}/assets/brand/icon.ico")
    configure_file(src/splashedit.rc.in ${CMAKE_CURRENT_BINARY_DIR}/splashedit.rc @ONLY)
    target_sources(splashedit PRIVATE ${CMAKE_CURRENT_BINARY_DIR}/splashedit.rc)
    set_target_properties(splashedit PROPERTIES WIN32_EXECUTABLE TRUE)
endif()
if(MSVC)
    target_compile_options(splashedit PRIVATE /W4 /utf-8)
else()
    target_compile_options(splashedit PRIVATE -Wall -Wextra)
endif()
