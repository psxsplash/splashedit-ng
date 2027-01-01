#include <algorithm>

#include "disc.hh"
#include "splashpack/baked/stages.hh"

namespace splash {

namespace splashpack_detail {

namespace baked_export {

void saveSplashpackAndGeo(BakedExport& bk) {
    auto& out = bk.out;
    auto& options = bk.options;
    auto& res = bk.res;
    auto& exporters = bk.exporters;
    auto& streamRegions = bk.streamRegions;
    auto& w = bk.w;
    auto& writeTri = bk.writeTri;
    auto& outPath = bk.outPath;
    ExportStats& st = res.stats;
    outPath = out;
    if (!options.dryRun) w.save(outPath);
    res.stats.splashpackBytes = w.pos();

    // ---- .geo: each region's triangles back to back, padded to a sector. A
    // scene that does not stream removes it, so a stale one is not shipped.
    {
        const fs::path geoPath = fs::path(outPath).replace_extension(".geo");
        if (!streamRegions.empty()) {
            BinWriter g;
            for (const StreamRegionOut& r : streamRegions) {
                const size_t start = g.pos();
                for (auto [object, tris] : r.objects)
                    for (const PsxTri& t : exporters[object].tris) writeTri(g, exporters[object], t);
                while (g.pos() < start + r.byteSize) g.u8(0);
            }
            if (!options.dryRun) g.save(geoPath);
            st.geoFileBytes = g.pos();
        } else if (!options.dryRun) {
            std::error_code ec;
            fs::remove(geoPath, ec);
        }
    }
}

void writeVramFile(BakedExport& bk) {
    auto& options = bk.options;
    auto& res = bk.res;
    auto& fontSheets = bk.fontSheets;
    auto& fontVram = bk.fontVram;
    auto& vram = bk.vram;
    const auto& clutCount = bk.clutCount;
    auto& outPath = bk.outPath;
    // ---- .vram
    BinWriter v;
    v.u8('V');
    v.u8('R');
    v.u16(uint16_t(vram.atlases.size()));
    v.u16(uint16_t(clutCount + (vram.fogMaskClut4 >= 0) + (vram.fogMaskClut8 >= 0)));
    v.u8(uint8_t(fontSheets.size()));
    v.u8(0);
    for (Atlas& a : vram.atlases) {
        v.u16(uint16_t(a.positionX));
        v.u16(uint16_t(a.positionY));
        v.u16(uint16_t(a.width));
        v.u16(uint16_t(Atlas::kHeight));
        for (uint16_t px : a.pixels) v.u16(px);
        v.align4();
    }
    for (const PsxTexture* t : vram.cluts) {
        v.u16(t->clutPackingX);
        v.u16(t->clutPackingY);
        v.u16(uint16_t(t->palette.size()));
        v.u16(0);
        for (uint16_t c : t->palette) v.u16(c);
        v.align4();
    }
    // Fog masks: entry 0 transparent, every other entry white with STP set.
    for (auto [id, length] : {std::pair{vram.fogMaskClut4, 16}, std::pair{vram.fogMaskClut8, 256}}) {
        if (id < 0) continue;
        v.u16(uint16_t(id & 63));
        v.u16(uint16_t(id >> 6));
        v.u16(uint16_t(length));
        v.u16(0);
        v.u16(0x0000);
        for (int i = 1; i < length; i++) v.u16(0xFFFF);
        v.align4();
    }
    for (size_t i = 0; i < fontSheets.size(); i++) {
        std::vector<uint8_t> px = fontSheets[i].vramBytes();
        v.u8(uint8_t(fontSheets[i].glyphWidth));
        v.u8(uint8_t(fontSheets[i].glyphHeight));
        v.u16(uint16_t(fontVram[i][0]));
        v.u16(uint16_t(fontVram[i][1]));
        v.u16(uint16_t(fontSheets[i].height));
        v.u32(uint32_t(px.size()));
        v.bytes(px.data(), px.size());
        v.align4();
    }
    if (!options.dryRun) v.save(fs::path(outPath).replace_extension(".vram"));
    res.stats.vramFileBytes = v.pos();
}

void writeSpuFile(BakedExport& bk) {
    auto& options = bk.options;
    auto& res = bk.res;
    auto& audioSources = bk.audioSources;
    auto& audioData = bk.audioData;
    auto& outPath = bk.outPath;
    ExportStats& st = res.stats;
    // ---- .spu
    BinWriter s;
    s.u8('S');
    s.u8('A');
    s.u16(uint16_t(audioSources.size()));
    for (size_t i = 0; i < audioSources.size(); i++) {
        const AudioComponent& a = *audioSources[i]->object->audio;
        s.u32(uint32_t(audioData[i].size()));
        s.u16(uint16_t(a.sampleRate));
        s.u8(a.loop ? 1 : 0);
        s.u8(uint8_t((a.reverbSend ? kClipReverbSend : 0) | (st.reverbPreset << kClipReserveShift)));
        for (uint8_t b : audioData[i]) s.u8(b);
        s.align4();
    }
    // The sound banks psxsplash loads with the scene, after the clips, where an
    // engine from before banks stops reading: 'B' 'K' count(u8) reverb preset(u8),
    // then each name as length(u8) and bytes (psxsplash src/audio/soundbank.hh). The
    // preset keeps banks out of the reverb's work area, as the clips' flags do; a
    // scene without clips has only this one, so it is there without banks too.
    std::vector<std::string> preload;
    for (const std::string& b : bk.scene.settings.preloadBanks) {
        if (!validBankName(b)) {
            res.warnings.push_back("Preloaded sound bank \"" + b + "\" is not a bank name; it is left out");
            continue;
        }
        if (std::find(preload.begin(), preload.end(), b) == preload.end()) preload.push_back(b);
    }
    if (preload.size() > kMaxBanksLoaded) {
        res.warnings.push_back("psxsplash holds " + std::to_string(kMaxBanksLoaded) +
                               " sound banks at once; the scene preloads only the first " +
                               std::to_string(kMaxBanksLoaded));
        preload.resize(kMaxBanksLoaded);
    }
    if (!preload.empty() || (audioSources.empty() && st.reverbPreset)) {
        s.u8('B');
        s.u8('K');
        s.u8(uint8_t(preload.size()));
        s.u8(uint8_t(st.reverbPreset));
        for (const std::string& b : preload) {
            s.u8(uint8_t(b.size()));
            for (char c : b) s.u8(uint8_t(c));
        }
    }
    if (!options.dryRun) s.save(fs::path(outPath).replace_extension(".spu"));
    res.stats.spuFileBytes = s.pos();
}

void fillMemoryStats(BakedExport& bk) {
    auto& options = bk.options;
    auto& res = bk.res;
    auto& exporters = bk.exporters;
    auto& fontSheets = bk.fontSheets;
    auto& vram = bk.vram;
    auto& audioData = bk.audioData;
    ExportStats& st = res.stats;
    const VramSettings& vs = options.vram;
    st.framebufferBytes = size_t(vs.resolutionX) * size_t(vs.resolutionY) * 2 * (vs.dualBuffering ? 2 : 1);
    for (const Atlas& a : vram.atlases) {
        st.atlasBytes += size_t(a.width) * Atlas::kHeight * 2;
        for (const PsxTexture* t : a.textures)
            st.textures.push_back({t->source, int(t->bitDepth), t->cutout, t->width, t->height,
                                   a.positionX + t->packingX, a.positionY + t->packingY, t->clutPackingX * 16,
                                   t->clutPackingY, t->hasPalette ? int(t->palette.size()) : 0});
    }
    for (const PsxTexture* t : vram.cluts) st.clutBytes += t->palette.size() * 2;
    for (const FontSheet& f : fontSheets) st.fontBytes += f.vramBytes().size();
    st.spuEnd = kSpuStart;
    for (const std::vector<uint8_t>& d : audioData)
        st.spuEnd = ((st.spuEnd + 15) & ~size_t(15)) + ((d.size() + 15) & ~size_t(15));
    for (const ExpObject& e : exporters) st.triangles += int(e.tris.size());
    if (objectsBindRam(st)) res.warnings.push_back(objectRamWarning(st));
    if (reverbOverflowsSpu(st)) res.warnings.push_back(reverbSpuWarning(st));
}

}  // namespace baked_export

}  // namespace splashpack_detail

}  // namespace splash
