#include "splashpack/internal.hh"

namespace splash {

// ---- memory card table (v21; psxsplash splashpack.cpp SPLASHPACKMemcard)

void checkMemCard(const MemCardSettings& mc, std::vector<std::string>& errors, std::vector<std::string>& warnings) {
    if (!mc.enabled) return;
    auto printable = [](const std::string& s) {
        return std::all_of(s.begin(), s.end(), [](char c) { return c >= 0x20 && c <= 0x7e; });
    };
    if (mc.region.size() != kMemCardRegionLen || !printable(mc.region))
        errors.push_back("Memory card region '" + mc.region +
                         "' must be exactly 2 ASCII letters: BA (America), BE (Europe) or BI (Japan)");
    else if (mc.region != "BA" && mc.region != "BE" && mc.region != "BI")
        warnings.push_back("Memory card region '" + mc.region +
                           "' is not one the BIOS knows: use BA (America), BE (Europe) or BI (Japan)");
    if (mc.product.empty())
        errors.push_back(
            "Memory card product code is empty: set the game's code, e.g. SLUS-00000; it starts every "
            "save's filename");
    else if (mc.product.size() > kMemCardProductMax)
        errors.push_back("Memory card product code '" + mc.product + "' is " + std::to_string(mc.product.size()) +
                         " characters, the splashpack stores 10: shorten it, e.g. SLUS-00000");
    else if (!printable(mc.product))
        errors.push_back("Memory card product code '" + mc.product +
                         "' must be plain ASCII letters, digits and '-', e.g. SLUS-00000");
    if (mc.title.size() > kMemCardTitleMax)
        errors.push_back("Memory card save title '" + mc.title + "' is " + std::to_string(mc.title.size()) +
                         " characters, the BIOS title holds 32: shorten it");
    else if (!printable(mc.title))
        errors.push_back("Memory card save title '" + mc.title +
                         "' has a character that is not plain ASCII: the console writes ASCII titles only, replace it");
    else if (mc.title.empty())
        warnings.push_back(
            "Memory card save title is empty, so the BIOS memory card screen shows saves with no name: "
            "set a title");
    else if (mc.title.find_first_of("\"'-\\~") != std::string::npos)
        warnings.push_back("Memory card save title '" + mc.title +
                           "' shows a '?' in the BIOS for each \" ' - \\ or ~ (no full-width form): leave them out");
    if (mc.icons.size() > kMemCardIconsMax)
        errors.push_back(std::to_string(mc.icons.size()) +
                         " memory card icon frames, the BIOS animates at most 3: remove the extra frames");
    else if (mc.icons.empty())
        warnings.push_back("Memory card saves have no icon, so the BIOS shows a blank square: add a 16x16 image");
}

// ---- sprite sheets (v22; psxsplash spritesystem.cpp SPLASHPACKSpriteSheet/Anim)

void checkSpriteSheets(const std::vector<SpriteSheet>& sheets,
                       const std::function<SpriteTextureSize(const SpriteSheet&)>& sizeOf,
                       std::vector<std::string>& errors, std::vector<std::string>& warnings) {
    if (sheets.size() > size_t(kMaxSpriteSheets))
        errors.push_back(std::to_string(sheets.size()) + " sprite sheets, psxsplash loads at most " +
                         std::to_string(kMaxSpriteSheets) + ": delete some or merge them into one texture");
    size_t anims = 0;
    for (const SpriteSheet& s : sheets) anims += s.anims.size();
    if (anims > size_t(kMaxSpriteAnims))
        errors.push_back(std::to_string(anims) + " sprite animations, psxsplash loads at most " +
                         std::to_string(kMaxSpriteAnims) + ": delete some");
    std::vector<std::string> sheetNames;
    std::map<std::string, std::string> animSheet;  // stored animation name -> the sheet it was first seen in
    for (size_t i = 0; i < sheets.size(); i++) {
        const SpriteSheet& s = sheets[i];
        const std::string where =
            s.name.empty() ? "sprite sheet " + std::to_string(i + 1) : "sprite sheet '" + s.name + "'";
        const std::string stored = truncateUtf16(s.name, 24);
        if (s.name.empty())
            errors.push_back(where + " has no name: Lua finds sheets by name (Sprite.SheetIndex)");
        else if (stored != s.name)
            warnings.push_back(where + ": the name is cut to 24 characters, '" + stored + "'");
        if (!s.name.empty()) {
            if (std::find(sheetNames.begin(), sheetNames.end(), stored) != sheetNames.end())
                errors.push_back("two sprite sheets are named '" + stored + "': rename one");
            sheetNames.push_back(stored);
        }
        const bool cellOk = s.cellW >= 1 && s.cellW <= 255 && s.cellH >= 1 && s.cellH <= 255;
        if (!cellOk)
            errors.push_back(where + ": the cell is " + std::to_string(s.cellW) + "x" + std::to_string(s.cellH) +
                             ", each side must be 1..255 pixels");
        int cells = -1;
        if (s.texture.empty()) {
            errors.push_back(where + " has no texture: pick an image");
        } else if (SpriteTextureSize sz = sizeOf(s); !sz.error.empty()) {
            errors.push_back(where + ": " + sz.error);
        } else if (cellOk) {
            if (sz.width % s.cellW || sz.height % s.cellH) {
                errors.push_back(where + ": the texture is " + std::to_string(sz.width) + "x" +
                                 std::to_string(sz.height) + ", not a whole number of " + std::to_string(s.cellW) +
                                 "x" + std::to_string(s.cellH) + " cells: change the cell size or the image");
            } else {
                const int cols = sz.width / s.cellW, rows = sz.height / s.cellH;
                cells = cols * rows;
                if (cells > 255)
                    errors.push_back(where + ": " + std::to_string(cols) + "x" + std::to_string(rows) + " = " +
                                     std::to_string(cells) + " cells, psxsplash numbers at most 255: use bigger cells");
            }
        }
        for (size_t k = 0; k < s.anims.size(); k++) {
            const SpriteAnim& a = s.anims[k];
            const std::string at =
                where + ", animation " + (a.name.empty() ? std::to_string(k + 1) : "'" + a.name + "'");
            const std::string an = truncateUtf16(a.name, 24);
            if (a.name.empty())
                errors.push_back(at + " has no name: Lua plays animations by name (Sprite.AnimIndex)");
            else if (an != a.name)
                warnings.push_back(at + ": the name is cut to 24 characters, '" + an + "'");
            if (!a.name.empty()) {
                auto [it, fresh] = animSheet.emplace(an, s.name);
                if (!fresh)
                    errors.push_back(
                        "two sprite animations are named '" + an + "' (sheets '" + it->second + "' and '" + s.name +
                        "'): Sprite.AnimIndex searches every sheet, so names must differ across the scene");
            }
            if (a.frameCount < 1)
                errors.push_back(at + ": " + std::to_string(a.frameCount) + " frames, it needs at least 1");
            if (a.frameDuration < 1 || a.frameDuration > 255)
                errors.push_back(at + ": each frame lasts " + std::to_string(a.frameDuration) +
                                 " vsyncs, it must be 1..255");
            if (a.firstFrame < 0 || (cells >= 0 && a.frameCount >= 1 && a.firstFrame + a.frameCount > cells))
                errors.push_back(
                    at + ": cells " + std::to_string(a.firstFrame) + ".." +
                    std::to_string(a.firstFrame + std::max(a.frameCount, 1) - 1) + " are outside the sheet" +
                    (cells >= 0 ? "'s " + std::to_string(cells) + " cells (0.." + std::to_string(cells - 1) + ")"
                                : ""));
        }
    }
    checkSpriteDirectionSets(sheets, warnings);
}

const std::vector<std::string>& spriteDirectionSuffixes(int n) {
    // Around the circle from yaw 0, the way yaw increases.
    static const std::vector<std::string> four = {"n", "e", "s", "w"},
                                          eight = {"n", "ne", "e", "se", "s", "sw", "w", "nw"}, none;
    return n == 4 ? four : n == 8 ? eight : none;
}

void checkSpriteDirectionSets(const std::vector<SpriteSheet>& sheets, std::vector<std::string>& warnings) {
    // The table psxsplash loads: every sheet's animations, sheet by sheet.
    struct Entry {
        size_t sheet;
        std::string suffix;
    };
    std::vector<std::string> bases;                                       // in order of first appearance
    std::map<std::string, std::vector<std::pair<size_t, Entry>>> byBase;  // base -> (table index, entry)
    const std::vector<std::string>& eight = spriteDirectionSuffixes(8);
    size_t index = 0;
    for (size_t i = 0; i < sheets.size(); i++)
        for (const SpriteAnim& a : sheets[i].anims) {
            const size_t us = a.name.rfind('_');
            if (us != std::string::npos && us > 0) {
                const std::string base = a.name.substr(0, us), suffix = a.name.substr(us + 1);
                if (std::find(eight.begin(), eight.end(), suffix) != eight.end()) {
                    if (!byBase.count(base)) bases.push_back(base);
                    byBase[base].push_back({index, {i, suffix}});
                }
            }
            index++;
        }
    for (const std::string& base : bases) {
        const auto& got = byBase[base];
        if (got.size() < 2) continue;  // one walk_n alone is just a name
        bool eightWay = false;
        for (const auto& g : got)
            if (g.second.suffix.size() == 2) eightWay = true;
        const int n = eightWay ? 8 : 4;
        const std::vector<std::string>& want = spriteDirectionSuffixes(n);
        std::vector<std::string> order;
        bool consecutive = true, oneSheet = true;
        for (size_t k = 0; k < got.size(); k++) {
            order.push_back(got[k].second.suffix);
            if (k && got[k].first != got[k - 1].first + 1) consecutive = false;
            if (got[k].second.sheet != got[0].second.sheet) oneSheet = false;
        }
        std::string missing;
        for (const std::string& s : want)
            if (std::find(order.begin(), order.end(), s) == order.end())
                missing += (missing.empty() ? "" : ", ") + base + "_" + s;
        auto join = [&](const std::vector<std::string>& v) {
            std::string o;
            for (const std::string& s : v) o += (o.empty() ? "" : " ") + s;
            return o;
        };
        const std::string call = "Sprite.SetFacingFromYaw(sprite, \"" + base + "_n\", " + std::to_string(n) + ", yaw)";
        const std::string head = "sprite animations " + base + "_*: ";
        if (!missing.empty())
            warnings.push_back(head + "no " + missing + ", so " + call +
                               " would play the wrong animation for some directions: add the missing ones");
        else if (order.size() != want.size())
            warnings.push_back(head + "a direction appears more than once, so " + call +
                               " would play the wrong animation");
        else if (order != want)
            warnings.push_back(head + "listed in the order " + join(order) + ", so " + call +
                               " would play the wrong animation: list them " + join(want));
        else if (!consecutive)
            warnings.push_back(head + "other animations sit between them in the table" +
                               (oneSheet ? "" : " (they are split across sprite sheets)") + ", so " + call +
                               " would play the wrong animation: keep them one after another in one sheet");
        else if (!oneSheet)
            warnings.push_back(head + "split across sprite sheets '" + sheets[got.front().second.sheet].name +
                               "' and '" + sheets[got.back().second.sheet].name + "'. " + call +
                               " works only while nothing is added between them: keep a set in one sheet");
    }
}

std::string spriteSheetPageError(const std::string& name, int u0, int v0, int width, int height) {
    if (u0 >= 0 && v0 >= 0 && u0 + width <= 256 && v0 + height <= 256) return {};
    return "sprite sheet '" + name + "': packed at " + std::to_string(u0) + "," + std::to_string(v0) +
           " in its texture page, its " + std::to_string(width) + "x" + std::to_string(height) +
           " texels run past the page's 256x256: use a smaller image or a lower bit depth";
}

// ---- tilemap (v23; psxsplash tilesystem.cpp SPLASHPACKTilemap, tilemath.hh TileCell/TileObject)

int tilesetIndex(const Tilemap& t, const std::vector<SpriteSheet>& sheets) {
    if (t.tileset.empty()) return -1;
    for (size_t i = 0; i < sheets.size(); i++)
        if (sheets[i].name == t.tileset) return int(i);
    return -1;
}

FlatTilemap flattenTilemap(const Tilemap& t) {
    FlatTilemap out;
    out.cells.assign(size_t(t.width * t.height) * 2, 0);
    std::map<int, int> nextId;  // kind -> the id the next auto-numbered object of it gets
    for (int y = 0; y < t.height; y++)
        for (int x = 0; x < t.width; x++) {
            const int bi = t.at(x, y);
            const size_t c = size_t(y * t.width + x) * 2;
            const TileBrush* b = bi >= 0 && bi < int(t.brushes.size()) ? &t.brushes[size_t(bi)] : nullptr;
            if (!b || b->cell < 0) {
                out.cells[c] = 0xFF;
                continue;
            }
            out.cells[c] = uint8_t(std::clamp(b->cell, 0, 254));
            out.cells[c + 1] = b->walkable ? 1 : 0;
            if (b->kind == 0) continue;
            const int kind = std::clamp(b->kind, 0, 255);
            int id = b->id;
            if (id < 0) {
                auto [it, fresh] = nextId.emplace(kind, 1);
                id = it->second++;
            }
            out.objects.push_back({uint8_t(kind), uint8_t(std::clamp(id, 0, 255)), uint16_t(x), uint16_t(y)});
        }
    return out;
}

void checkTilemap(const Tilemap& t, const std::vector<SpriteSheet>& sheets,
                  const std::function<int(size_t)>& sheetCells, std::vector<std::string>& errors) {
    const int sheet = tilesetIndex(t, sheets);
    if (t.tileset.empty())
        errors.push_back("The tilemap has no tileset: pick the sprite sheet its tiles are drawn from");
    else if (sheet < 0)
        errors.push_back("The tilemap's tileset '" + t.tileset + "' is not one of the scene's sprite sheets: pick one");
    const int cells = sheet >= 0 ? sheetCells(size_t(sheet)) : -1;
    for (size_t i = 0; i < t.brushes.size(); i++) {
        const TileBrush& b = t.brushes[i];
        const std::string where = "Tile brush " + (b.name.empty() ? std::to_string(i + 1) : "'" + b.name + "'");
        if (b.cell < -1)
            errors.push_back(where + " draws tileset cell " + std::to_string(b.cell) + ": use -1 for a hole");
        else if (cells >= 0 && b.cell >= cells)
            errors.push_back(where + " draws tileset cell " + std::to_string(b.cell) + ", but '" + t.tileset +
                             "' has " + std::to_string(cells) + " (0.." + std::to_string(cells - 1) + ")");
    }
    size_t missing = 0;
    for (int c : t.cells)
        if (c >= int(t.brushes.size())) missing++;
    if (missing)
        errors.push_back(std::to_string(missing) + (missing == 1 ? " tilemap cell is" : " tilemap cells are") +
                         " painted with a brush that no longer exists: repaint or erase them");
    const size_t objects = flattenTilemap(t).objects.size();
    if (objects > size_t(kMaxTileObjects))
        errors.push_back(std::to_string(objects) + " tilemap object tiles, psxsplash holds at most " +
                         std::to_string(kMaxTileObjects) + ": paint fewer cells with brushes that have a kind");
}

namespace splashpack_detail {

// The sprite table: `count` 20-byte sheet records, then 12-byte animation
// records, then their NUL-terminated names (absolute offsets). Each sheet's
// texture is placed already. Returns the table's size from its start.
size_t writeSpriteTable(BinWriter& w, size_t tableOffsetPos, const std::vector<SpriteSheet>& sheets,
                        const std::vector<PsxTexture*>& textures) {
    w.align4();
    const size_t start = w.pos();
    w.patchU32(tableOffsetPos, uint32_t(start));
    std::vector<size_t> namePos;
    std::vector<std::string> names;
    for (size_t i = 0; i < sheets.size(); i++) {
        const SpriteSheet& s = sheets[i];
        const PsxTexture& t = *textures[i];
        const int u0 = t.packingX * (16 / int(t.bitDepth)), v0 = t.packingY;
        namePos.push_back(w.pos());
        names.push_back(truncateUtf16(s.name, 24));
        w.u32(0);
        w.u8(t.texpageX);
        w.u8(t.texpageY);
        w.u8(uint8_t(u0));
        w.u8(uint8_t(v0));
        w.u16(t.clutPackingX);
        w.u16(t.clutPackingY);
        w.u8(uint8_t(s.cellW));
        w.u8(uint8_t(s.cellH));
        w.u8(uint8_t(t.width / s.cellW));
        w.u8(uint8_t(t.height / s.cellH));
        w.u8(t.bitDepth == BitDepth::Bpp4 ? 0 : t.bitDepth == BitDepth::Bpp8 ? 1 : 2);
        w.u8(0);
        w.u16(0);
    }
    for (size_t i = 0; i < sheets.size(); i++)
        for (const SpriteAnim& a : sheets[i].anims) {
            namePos.push_back(w.pos());
            names.push_back(truncateUtf16(a.name, 24));
            w.u32(0);
            w.u8(uint8_t(i));
            w.u8(uint8_t(a.firstFrame));
            w.u8(uint8_t(a.frameCount));
            w.u8(uint8_t(a.frameDuration));
            w.u8(a.loop ? 1 : 0);
            w.u8(0);
            w.u16(0);
        }
    for (size_t i = 0; i < names.size(); i++) {
        w.patchU32(namePos[i], uint32_t(w.pos()));
        w.bytes(names[i].data(), names[i].size());
        w.u8(0);
    }
    return w.pos() - start;
}

}  // namespace splashpack_detail

}  // namespace splash
