#include "splashpack/baked/stages.hh"
#include "splashpack/internal.hh"

namespace splash {

namespace splashpack_detail {

ExportResult exportSplashpackBaked(const Scene& scene, const fs::path& root, const fs::path& out,
                                   const ExportOptions& projectOptions, const GeneratedLua* gen) {
    using namespace baked_export;
    BakedExport bk(scene, root, out, projectOptions, gen);
    if (auto r = beginExport(bk)) return std::move(*r);
    setupLoaders(bk);
    buildMemCard(bk);
    collectLights(bk);
    if (auto r = collectExporters(bk)) return std::move(*r);
    if (auto r = copySpawnPools(bk)) return std::move(*r);
    orderExporters(bk);
    if (auto r = listSpawnPools(bk)) return std::move(*r);
    if (auto r = bakeSkins(bk)) return std::move(*r);
    if (auto r = buildTriangles(bk)) return std::move(*r);
    prepareCanvases(bk);
    if (auto r = convertSpriteSheets(bk)) return std::move(*r);
    if (auto r = findPlayer(bk)) return std::move(*r);
    if (auto r = buildNavMesh(bk)) return std::move(*r);
    bakeBackgrounds(bk);
    packTextures(bk);
    checkBackgroundVram(bk);
    checkSpriteSheetPages(bk);
    if (auto r = buildVramMap(bk)) return std::move(*r);
    remapTextures(bk);
    if (auto r = loadScriptsAndAudio(bk)) return std::move(*r);
    sizeOrderingTable(bk);
    planWorldStreaming(bk);
    buildSceneBvh(bk);
    if (auto r = buildRoomsAndReverb(bk)) return std::move(*r);
    prepareTableCounts(bk);
    if (auto r = buildNavigation(bk)) return std::move(*r);
    collectShadows(bk);
    collectShine(bk);
    if (auto r = collectParticles(bk)) return std::move(*r);
    sizeBumpAllocator(bk);
    checkSorting(bk);
    packMeshes(bk);
    writeHeader(bk);
    writeLuaMetadata(bk);
    writeGameObjects(bk);
    writeColliders(bk);
    writeTriggerBoxes(bk);
    writeBvh(bk);
    writeInteractables(bk);
    writeAgents(bk);
    writeNavAndRooms(bk);
    writeAtlasAndClutTables(bk);
    writeLuaData(bk);
    writeMeshData(bk);
    writeObjectNames(bk);
    writeAudioTable(bk);
    if (auto r = writeSequenceTables(bk)) return std::move(*r);
    writeSkins(bk);
    writeUiAndSprites(bk);
    writeTilemapTable(bk);
    writeLights(bk);
    writeShadows(bk);
    writeBackgrounds(bk);
    writeShine(bk);
    writeParticleTable(bk);
    writeLodTable(bk);
    writeStartSounds(bk);
    writeMovingPlatforms(bk);
    writeMemCardRecord(bk);
    writeStreamTable(bk);
    writeSpawnPools(bk);
    writeTerrains(bk);
    saveSplashpackAndGeo(bk);
    writeVramFile(bk);
    writeSpuFile(bk);
    fillMemoryStats(bk);
    return std::move(bk.res);
}

}  // namespace splashpack_detail

}  // namespace splash
