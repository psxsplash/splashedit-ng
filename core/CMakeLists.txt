set(RECAST_DIR ${recastnavigation_SOURCE_DIR}/Recast)
add_library(recast STATIC
    ${RECAST_DIR}/Source/Recast.cpp
    ${RECAST_DIR}/Source/RecastAlloc.cpp
    ${RECAST_DIR}/Source/RecastArea.cpp
    ${RECAST_DIR}/Source/RecastAssert.cpp
    ${RECAST_DIR}/Source/RecastContour.cpp
    ${RECAST_DIR}/Source/RecastFilter.cpp
    ${RECAST_DIR}/Source/RecastLayers.cpp
    ${RECAST_DIR}/Source/RecastMesh.cpp
    ${RECAST_DIR}/Source/RecastMeshDetail.cpp
    ${RECAST_DIR}/Source/RecastRasterization.cpp
    ${RECAST_DIR}/Source/RecastRegion.cpp)
target_include_directories(recast SYSTEM PUBLIC ${RECAST_DIR}/Include)
# Same float rules as splashcore: the nav mesh has to match DotRecast's.
if(MSVC)
    target_compile_options(recast PRIVATE /fp:precise)
else()
    target_compile_options(recast PRIVATE -ffp-contract=off)
endif()

# psxlua's compiler with PS1 number semantics (core/psxlua/psxlua_host.h,
# force-included) and PS1 chunk layout (core/psxlua/ldump_psx.c).
set(PSXLUA_DIR ${psxlua_SOURCE_DIR}/src)
add_library(psxlua STATIC
    ${PSXLUA_DIR}/lapi.c
    ${PSXLUA_DIR}/lcode.c
    ${PSXLUA_DIR}/lctype.c
    ${PSXLUA_DIR}/ldebug.c
    ${PSXLUA_DIR}/ldo.c
    ${PSXLUA_DIR}/lfunc.c
    ${PSXLUA_DIR}/lgc.c
    ${PSXLUA_DIR}/llex.c
    ${PSXLUA_DIR}/llibc.c
    ${PSXLUA_DIR}/lmem.c
    ${PSXLUA_DIR}/lobject.c
    ${PSXLUA_DIR}/lopcodes.c
    ${PSXLUA_DIR}/lparser.c
    ${PSXLUA_DIR}/lstate.c
    ${PSXLUA_DIR}/lstring.c
    ${PSXLUA_DIR}/ltable.c
    ${PSXLUA_DIR}/ltm.c
    ${PSXLUA_DIR}/lundump.c
    ${PSXLUA_DIR}/lvm.c
    ${PSXLUA_DIR}/lzio.c
    psxlua/ldump_psx.c
    psxlua/psxlua_compile.c)
target_include_directories(psxlua PRIVATE ${PSXLUA_DIR})
target_include_directories(psxlua PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/psxlua)
target_compile_definitions(psxlua PRIVATE LUA_COMPAT_ALL)
set(PSXLUA_HOST_H ${CMAKE_CURRENT_SOURCE_DIR}/psxlua/psxlua_host.h)
if(MSVC)
    target_compile_options(psxlua PRIVATE /FI${PSXLUA_HOST_H} /w)
else()
    target_compile_options(psxlua PRIVATE -include ${PSXLUA_HOST_H} -w -fsigned-char -fwrapv)
endif()

# libpsxav (the encoder psxavenc uses), plain C.
add_library(psxav STATIC ${psxavenc_SOURCE_DIR}/libpsxav/adpcm.c ${psxavenc_SOURCE_DIR}/libpsxav/cdrom.c)
target_include_directories(psxav PUBLIC ${psxavenc_SOURCE_DIR}/libpsxav)
# C11 for _Static_assert (MSVC defaults to an older C).
set_target_properties(psxav PROPERTIES C_STANDARD 11 C_STANDARD_REQUIRED ON)
if(NOT MSVC)
    target_compile_options(psxav PRIVATE -w)
endif()

# stb_vorbis decodes Ogg Vorbis audio clips (audio.cpp).
add_library(stbvorbis STATIC vorbis.c)
target_include_directories(stbvorbis PRIVATE ${stb_SOURCE_DIR})
if(MSVC)
    target_compile_options(stbvorbis PRIVATE /w)
else()
    target_compile_options(stbvorbis PRIVATE -w)
endif()

# LZ4's block compressor, for archive discs (disc/archive.cpp): the library alone.
add_library(lz4 STATIC ${lz4_SOURCE_DIR}/lib/lz4.c ${lz4_SOURCE_DIR}/lib/lz4hc.c)
target_include_directories(lz4 PUBLIC ${lz4_SOURCE_DIR}/lib)

add_library(splashcore STATIC
    audio.cpp
    blend.cpp
    blocks/catalogue.cpp
    blocks/json.cpp
    blocks/lua.cpp
    disc/archive.cpp
    disc/export.cpp
    disc/image.cpp
    disc/iso.cpp
    disc/licence.cpp
    disc/loadtime.cpp
    disc/movie.cpp
    disc/sector.cpp
    disc/settings.cpp
    player/player.cpp
    player/exe.cpp
    webexport.cpp
    font.cpp
    licencesim.cpp
    licencetmd.cpp
    scene/common.cpp
    scene/components.cpp
    scene/object.cpp
    scene/settings.cpp
    scene/ui.cpp
    scene/cutscene.cpp
    scene/scene.cpp
    scene/prefab.cpp
    scene/mesh.cpp
    scene/vram.cpp
    path/curve.cpp
    path/bake.cpp
    particles.cpp
    strings.cpp
    timelineevents.cpp
    terrain.cpp
    skin.cpp
    texture/quantize.cpp
    texture/convert.cpp
    texture/palette.cpp
    vrampacker.cpp
    background.cpp
    bvh.cpp
    navregion.cpp
    rooms.cpp
    splashpack/agent.cpp
    splashpack/baked.cpp
    splashpack/baked/features.cpp
    splashpack/baked/files.cpp
    splashpack/baked/header.cpp
    splashpack/baked/objects.cpp
    splashpack/baked/tables.cpp
    splashpack/baked/textures.cpp
    splashpack/baked/world.cpp
    splashpack/budget.cpp
    splashpack/checks.cpp
    splashpack/export.cpp
    splashpack/lighting.cpp
    splashpack/mesh.cpp
    splashpack/sequences.cpp
    splashpack/streaming.cpp
    splashpack/ui.cpp
    splashpack/util.cpp
    worldstream.cpp
    luacompile.cpp
    luascan.cpp
    import/common.cpp
    import/geometry.cpp
    import/rig.cpp
    import/finish.cpp
    import/gltf.cpp
    import/ufbx.cpp
    import/model.cpp
    import/settings.cpp
    import/detail.cpp
    simplify.cpp
    decal.cpp
    unity_import/yaml.cpp
    unity_import/project.cpp
    unity_import/builtin_meshes.cpp
    unity_import/scene_build.cpp
    unity_import/assets.cpp
    unity_import/ui.cpp
    unity_import/convert.cpp
    unity_import/project_import.cpp
    gpudump.cpp
    gpu_raster.cpp
    ${ufbx_SOURCE_DIR}/ufbx.c
    stb_impl.cpp)
target_include_directories(splashcore PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_include_directories(splashcore SYSTEM PRIVATE ${stb_SOURCE_DIR} ${dr_libs_SOURCE_DIR} ${cgltf_SOURCE_DIR} ${ufbx_SOURCE_DIR})
# .blend import runs Blender from a worker thread (blend.cpp).
find_package(Threads REQUIRED)
target_link_libraries(splashcore PUBLIC nlohmann_json::nlohmann_json Threads::Threads PRIVATE recast psxlua psxav stbvorbis meshoptimizer lz4)
# The writer reproduces SplashEdit 2.4's float results bit for bit: no FMA
# contraction, no fast-math.
if(MSVC)
    target_compile_options(splashcore PRIVATE /W4 /fp:precise)
else()
    target_compile_options(splashcore PRIVATE -Wall -Wextra -ffp-contract=off)
endif()
