#include "project_file.hh"
#include "splashpack/internal.hh"
#include "splashpack/templates.hh"
#include "timelineevents.hh"

namespace splash {

// Warnings ahead of the ones there, which the sort errors point at.
static void putFirst(ExportResult& res, const std::vector<std::string>& warnings) {
    res.warnings.insert(res.warnings.begin(), warnings.begin(), warnings.end());
    for (ExportStats::SortError& e : res.stats.sortErrors)
        if (e.warning >= 0) e.warning += int(warnings.size());
}

ExportResult exportSplashpack(const Scene& scene, const fs::path& root, const fs::path& out,
                              const ExportOptions& options) {
    // A project file that cannot be read would export with every setting at its default.
    if (std::string bad = projectFileError(root); !bad.empty()) {
        ExportResult res;
        res.errors.push_back(std::move(bad));
        return res;
    }
    ExportResult lods;
    if (const std::optional<Scene> expanded = expandLods(scene, root, lods)) {
        if (!lods.ok()) return lods;
        ExportResult res = exportSplashpack(*expanded, root, out, options);
        // Indices into the scene as given, which has no versions in it.
        const std::vector<FlatObject> flat = flatten(*expanded);
        const auto inScene = [&](int& index) {
            index -= int(std::count_if(flat.begin(), flat.begin() + index,
                                       [](const FlatObject& f) { return isLodVersion(*f.object); }));
        };
        for (ExportStats::WalkoffInfo& w : res.stats.walkoffZones) inScene(w.flatIndex);
        for (ExportStats::AgentInfo& a : res.stats.agents) inScene(a.flatIndex);
        putFirst(res, lods.warnings);
        return res;
    }
    // Localised strings first: keyed UI texts take the default language, and
    // the scene's keys become the strings library.
    const StringTable table = readStringTable(stringTablePath(root));
    StringsBake sb = bakeStrings(scene, table, root, [&](const std::string& p) {
        std::string src = readFile(root / p);
        if (fs::path(p).extension() == ".blocks") src = blocksFileToLua(src, p);
        return src;
    });
    ExportResult res = exportSplashpackPaths(sb.scene, root, out, options, sb);
    if (!sb.library.empty()) res.stats.stringsLuaBytes = sb.luaHeapBytes;
    // Remember language on memory card: the library loads it with MemCard.Load
    // when the game starts (core/strings.cpp), so the card buffer is allocated.
    if (!sb.library.empty() && table.rememberOnCard && res.stats.memCardUse.empty())
        res.stats.memCardUse = sb.libraryPath + ": loads the language from the card";
    putFirst(res, sb.warnings);
    return res;
}

namespace splashpack_detail {

ExportResult exportSplashpackPaths(const Scene& scene, const fs::path& root, const fs::path& out,
                                   const ExportOptions& options, const StringsBake& sb) {
    if (const int h = scene.settings.projectionH; h < 1 || h > kSceneMaxH) {
        ExportResult res;
        res.errors.push_back("field of view: projectionH " + std::to_string(h) +
                             " is outside 1 to 1024, what psxsplash takes");
        return res;
    }
    // A name the generated Lua could not carry fails before any script compiles.
    if (std::vector<std::string> bad = timelineEventProblems(scene.timelineEvents); !bad.empty()) {
        ExportResult res;
        res.errors = std::move(bad);
        return res;
    }
    GeneratedLua strings;
    if (!sb.library.empty()) {
        strings.files[sb.libraryPath] = sb.library;
        strings.strings = sb.libraryPath;
    }
    if (std::string ev = timelineEventsLua(scene.timelineEvents); !ev.empty()) {
        strings.files[kTimelineEventsPath] = std::move(ev);
        strings.events = kTimelineEventsPath;
    }
    const GeneratedLua* str = strings.files.empty() ? nullptr : &strings;
    if (!sceneUsesPaths(scene)) return exportSplashpackBaked(scene, root, out, options, str);
    PathBake pb = bakePaths(scene, [&](const std::string& p) { return readFile(root / p); });
    GeneratedLua gen{pb.files, pb.libraryPath, pb.hostPath, pb.hostUserScript, strings.strings, strings.events};
    gen.files.insert(strings.files.begin(), strings.files.end());
    ExportResult res;
    if (pb.errors.empty()) res = exportSplashpackBaked(pb.scene, root, out, options, &gen);
    // An agent walks the nav regions: points of its path off them it can only get near.
    if (!res.stats.navOutlines.empty())
        for (const auto& [agent, route] : pb.agentRoutes) {
            int off = 0;
            for (const Vec3& p : route) {
                bool in = false;
                for (const std::vector<Vec3>& poly : res.stats.navOutlines) {
                    bool c = false;
                    for (size_t i = 0, j = poly.size() - 1; i < poly.size(); j = i++)
                        if ((poly[i].z > p.z) != (poly[j].z > p.z) &&
                            p.x < (poly[j].x - poly[i].x) * (p.z - poly[i].z) / (poly[j].z - poly[i].z) + poly[i].x)
                            c = !c;
                    if (c) {
                        in = true;
                        break;
                    }
                }
                off += !in;
            }
            if (off > 0)
                res.warnings.push_back("'" + agent + "' follows a path that leaves the nav regions at " +
                                       std::to_string(off) + " of its " + std::to_string(route.size()) +
                                       " points: it walks only as near as the nav allows there");
        }
    res.errors.insert(res.errors.begin(), pb.errors.begin(), pb.errors.end());
    putFirst(res, pb.warnings);
    return res;
}

}  // namespace splashpack_detail

std::vector<ExportResult> exportBuild(const std::vector<const Scene*>& scenes, const fs::path& root,
                                      const std::function<fs::path(size_t)>& out, const ExportOptions& options) {
    std::vector<ExportResult> res(scenes.size());
    // One scene, its render buffers set when `ot`/`bump` are not 0.
    auto one = [&](size_t i, uint32_t ot, uint32_t bump) {
        ExportResult r;
        try {
            Scene scene = *scenes[i];
            r.errors = resolvePrefabs(scene, root);
            if (!r.ok()) return r;
            if (ot) scene.settings.orderingTableSize = int(ot);
            if (bump) scene.settings.bumpAllocatorSize = int(bump);
            const fs::path spk = out(i);
            r = exportSplashpack(scene, root, spk, options);
            if (r.ok() && !scene.settings.loadingCanvas.empty()) {
                ExportResult lr = exportLoaderPack(scene, root, fs::path(spk).replace_extension(".loading"), options);
                r.errors.insert(r.errors.end(), lr.errors.begin(), lr.errors.end());
                r.warnings.insert(r.warnings.end(), lr.warnings.begin(), lr.warnings.end());
            }
        } catch (const std::exception& e) {
            r.errors.push_back(e.what());
        }
        return r;
    };
    // The later scenes first: what they need is what scene 0 has to allocate.
    uint32_t maxOt = 0, maxBump = 0;
    for (size_t i = 1; i < scenes.size(); ++i) {
        res[i] = one(i, 0, 0);
        maxOt = std::max(maxOt, res[i].stats.orderingTableSize);
        maxBump = std::max(maxBump, res[i].stats.bumpAllocatorSize);
    }
    if (scenes.empty()) return res;
    res[0] = one(0, 0, 0);
    const ExportStats& alone = res[0].stats;
    if (res[0].ok() && (alone.orderingTableSize < maxOt || alone.bumpAllocatorSize < maxBump)) {
        const uint32_t ownOt = alone.orderingTableSize, ownBump = alone.bumpAllocatorSize;
        res[0] = one(0, std::max(ownOt, maxOt), std::max(ownBump, maxBump));
        res[0].stats.ownOrderingTableSize = ownOt;
        res[0].stats.ownBumpAllocatorSize = ownBump;
    }
    uint32_t used = 0;
    for (const ExportResult& r : res) {
        if (!r.ok()) return res;
        used |= r.stats.features;
    }
    const uint32_t unused = options.unusedFeatures.value_or(kOptionalFeatures & ~used);
    if (used & unused) {
        res[0].errors.push_back("the game that runs started without " + featureNames(used & unused) +
                                ", which it needs now: stop it and press Play again");
        return res;
    }
    for (size_t i = 0; i < scenes.size(); ++i) {
        res[i].stats.unusedFeatures = unused;
        if (options.dryRun) continue;
        std::fstream f(out(i), std::ios::binary | std::ios::in | std::ios::out);
        const char word[4] = {char(unused), char(unused >> 8), char(unused >> 16), char(unused >> 24)};
        f.seekp(kHeaderUnusedFeatures);
        f.write(word, sizeof word);
        f.close();
        if (!f) res[i].errors.push_back("cannot write " + out(i).string());
    }
    return res;
}

ExportResult exportLoaderPack(const Scene& scene, const fs::path& root, const fs::path& out,
                              const ExportOptions& options) {
    ExportResult res;
    const std::string& lc = scene.settings.loadingCanvas;
    if (lc.empty()) {
        if (!options.dryRun) {
            std::error_code ec;
            fs::remove(out, ec);
        }
        return res;
    }
    auto found =
        std::find_if(scene.canvases.begin(), scene.canvases.end(), [&](const UICanvas& c) { return c.name == lc; });
    if (found == scene.canvases.end()) {
        res.errors.push_back("loading screen: no canvas named '" + lc + "'");
        return res;
    }
    std::vector<UICanvas> canvases{*found};
    stripUnknownElements(canvases, res);
    for (const UIElement& e : canvases[0].elements)
        if (e.type == UIElementType::Line)
            res.warnings.push_back("loading screen '" + lc + "', element '" + e.name +
                                   "': psxsplash does not draw lines on the loading screen");

    // Keyed texts: the element carries the default language, and the texts that
    // are not the same in every language go in a table psxsplash picks from.
    // exportSplashpack warns about what a language cannot show here as well.
    const StringTable table = readStringTable(stringTablePath(root));
    std::vector<std::pair<uint32_t, std::vector<std::string>>> translated;  // element index, languages 2...
    for (size_t i = 0; i < canvases[0].elements.size(); i++) {
        UIElement& e = canvases[0].elements[i];
        if (e.type != UIElementType::Text || e.textKey.empty() || !table.find(e.textKey)) continue;
        if (const std::string* t = table.text(e.textKey, 0); t && !t->empty()) e.text = *t;
        std::vector<std::string> others;
        for (size_t l = 1; l < table.languages.size(); l++) {
            const std::string* t = table.text(e.textKey, int(l));
            others.push_back(t && !t->empty() ? *t : e.text);
        }
        if (std::any_of(others.begin(), others.end(), [&](const std::string& t) { return t != e.text; }))
            translated.emplace_back(uint32_t(i), std::move(others));
    }

    // The images that move: psxsplash keeps each frame as it is on screen, in RAM.
    struct Moving {
        uint16_t element;
        const SpriteAnim* anim;
    };
    std::vector<Moving> moving;
    size_t pictures = 0;
    for (size_t i = 0; i < canvases[0].elements.size(); i++) {
        const UIElement& e = canvases[0].elements[i];
        if (e.type != UIElementType::Image || e.anim.empty() || !e.animAtStart || !e.visible) continue;
        for (const SpriteSheet& s : scene.spriteSheets)
            for (const SpriteAnim& a : s.anims)
                if (s.name == e.sheet && a.name == e.anim && a.frameCount > 1) {
                    moving.push_back({uint16_t(i), &a});
                    pictures +=
                        size_t(std::max(0, e.rect[2])) * size_t(std::max(0, e.rect[3])) * 2 * size_t(a.frameCount);
                }
    }
    if (moving.size() > kMaxLoadingAnims) {
        res.warnings.push_back("loading screen '" + lc + "': " + std::to_string(moving.size()) +
                               " images have an animation, only the first " + std::to_string(kMaxLoadingAnims) +
                               " move");
        moving.resize(kMaxLoadingAnims);
    }
    if (pictures > 64 * 1024)
        res.warnings.push_back("loading screen '" + lc + "': its animations take " + std::to_string(pictures / 1024) +
                               " KB of RAM while the scene loads. Without room for that they stand still: use a "
                               "smaller image or fewer frames");

    // Only the fonts this canvas uses, in scene order.
    Scene fontScene;
    fontScene.spriteSheets = scene.spriteSheets;  // for sheet-backed images
    for (const UIFont& f : scene.fonts)
        for (const UIElement& e : canvases[0].elements)
            if (e.type == UIElementType::Text && effectiveFont(canvases[0], e) == f.name) {
                fontScene.fonts.push_back(f);
                break;
            }

    std::map<std::string, Image> images;
    auto imageFor = [&](const std::string& p) -> const Image& {
        auto it = images.find(p);
        if (it == images.end()) it = images.emplace(p, loadImage(root / p)).first;
        return it->second;
    };
    std::deque<PsxTexture> store;
    std::vector<std::vector<PsxTexture*>> uiTextures(1);
    std::vector<std::vector<int>> uiSheets(1);
    std::vector<FontSheet> sheets;
    std::vector<std::array<int, 2>> fontVram;
    std::map<std::string, int> fontIndex;
    prepareUi(fontScene, canvases, root, options.vram, imageFor, store, uiTextures, uiSheets, false, sheets, fontVram,
              fontIndex, res);
    if (!res.ok()) return res;
    std::vector<PsxTexture*> all;
    for (PsxTexture* t : uiTextures[0])
        if (t) all.push_back(t);
    VramLayout vram = packVram(all, options.vram, res.errors);
    if (!res.ok()) return res;
    // A sheet-backed image steps through its cells with 8-bit texture
    // coordinates, as a sprite does: its copy of the sheet must sit in one page.
    for (size_t ei = 0; ei < uiTextures[0].size(); ei++)
        if (const PsxTexture* t = uiTextures[0][ei]; t && uiSheets[0][ei] >= 0) {
            const std::string e =
                spriteSheetPageError(fontScene.spriteSheets[size_t(uiSheets[0][ei])].name,
                                     t->packingX * (16 / int(t->bitDepth)), t->packingY, t->width, t->height);
            if (!e.empty()) res.errors.push_back("loading screen: " + e);
        }
    if (!res.ok()) return res;
    const std::vector<const PsxTexture*>& cluts = vram.cluts;
    if (vram.atlases.size() > 255 || cluts.size() > 255 || sheets.size() > 255) {
        res.errors.push_back("loading screen '" + lc + "': too many textures");
        return res;
    }

    // Header (LoaderPackHeader, 16 bytes, and the offsets of the language table
    // and the animations when there are such), atlas and CLUT records, then the 4-aligned pixel, CLUT and
    // font blobs, the splashpack's UI table and the language table.
    BinWriter w;
    w.u8('L');
    w.u8('P');
    w.u16(!moving.empty() ? 4 : translated.empty() ? 2 : 3);
    w.u8(uint8_t(sheets.size()));
    w.u8(1);
    w.u16(uint16_t(options.vram.resolutionX));
    w.u16(uint16_t(options.vram.resolutionY));
    w.u8(uint8_t(vram.atlases.size()));
    w.u8(uint8_t(cluts.size()));
    const size_t tableOffsetPos = w.pos();
    w.u32(0);
    const size_t languagesPos = w.pos();
    if (!translated.empty() || !moving.empty()) w.u32(0);
    const size_t movingPos = w.pos();
    if (!moving.empty()) w.u32(0);
    std::vector<size_t> atlasPos, clutPos;
    for (const Atlas& a : vram.atlases) {
        atlasPos.push_back(w.pos());
        w.u32(0);
        w.u16(uint16_t(a.width));
        w.u16(uint16_t(Atlas::kHeight));
        w.u16(uint16_t(a.positionX));
        w.u16(uint16_t(a.positionY));
    }
    for (const PsxTexture* t : cluts) {
        clutPos.push_back(w.pos());
        w.u32(0);
        w.u16(t->clutPackingX);
        w.u16(t->clutPackingY);
        w.u16(uint16_t(t->palette.size()));
        w.u16(0);
    }
    for (size_t i = 0; i < vram.atlases.size(); i++) {
        w.align4();
        w.patchU32(atlasPos[i], uint32_t(w.pos()));
        for (uint16_t px : vram.atlases[i].pixels) w.u16(px);
    }
    for (size_t i = 0; i < cluts.size(); i++) {
        w.align4();
        w.patchU32(clutPos[i], uint32_t(w.pos()));
        for (uint16_t c : cluts[i]->palette) w.u16(c);
    }
    std::vector<uint32_t> fontOffsets;
    for (const FontSheet& sh : sheets) {
        w.align4();
        fontOffsets.push_back(uint32_t(w.pos()));
        std::vector<uint8_t> px = sh.vramBytes();
        w.bytes(px.data(), px.size());
    }
    writeUi(w, tableOffsetPos, canvases, uiTextures, sheets, fontVram, fontIndex, options.vram, uiSheets,
            fontScene.spriteSheets, {}, &fontOffsets);
    if (!translated.empty()) {
        w.align4();
        w.patchU32(languagesPos, uint32_t(w.pos()));
        w.u16(uint16_t(table.languages.size()));
        w.u16(uint16_t(translated.size()));
        std::vector<size_t> textPos;
        for (const auto& [element, texts] : translated) {
            w.u32(element);
            for (size_t l = 0; l < texts.size(); l++) {
                textPos.push_back(w.pos());
                w.u32(0);
            }
        }
        size_t at = 0;
        for (const auto& [element, texts] : translated)
            for (const std::string& t : texts) {
                w.patchU32(textPos[at++], uint32_t(w.pos()));
                w.bytes(t.c_str(), t.size() + 1);
            }
    }
    if (!moving.empty()) {
        w.align4();
        w.patchU32(movingPos, uint32_t(w.pos()));
        w.u32(uint32_t(moving.size()));
        for (const Moving& m : moving) {
            w.u16(m.element);
            w.u8(uint8_t(m.anim->firstFrame));
            w.u8(uint8_t(m.anim->frameCount));
            w.u8(uint8_t(m.anim->frameDuration));
            w.u8(m.anim->loop ? 1 : 0);
            w.u16(0);
        }
    }
    // The pack sits in RAM next to the old scene until it is drawn.
    if (w.pos() > 128 * 1024)
        res.warnings.push_back("loading screen '" + lc + "' is " + std::to_string(w.pos() / 1024) +
                               " KB; it shares RAM with the previous scene while loading, keep it small");
    if (!options.dryRun) w.save(out);
    return res;
}

}  // namespace splash
