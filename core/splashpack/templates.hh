#pragma once

// Function templates of the splashpack writer, instantiated with the image
// loader of the export that calls them.

#include "splashpack/internal.hh"

namespace splash {

namespace splashpack_detail {

// Decals (core/decal.hh): every decal object's box clipped onto the static
// meshes under it, appended to that object's own triangles (a decal object
// without a mesh ships as an object with only these) with Tri flag 0x8, in its
// texture converted at 8 bpp (texels under half alpha transparent). Corner
// colours are the decal colour times the surface's baked colour there.
template <class ImageFor>
void addDecals(std::vector<ExpObject>& exporters, std::deque<PsxTexture>& textureStore, ImageFor& imageFor, float gte,
               ExportResult& res) {
    std::vector<size_t> decals;
    for (size_t i = 0; i < exporters.size(); i++)
        if (exporters[i].obj->decal) decals.push_back(i);
    // The surfaces are the triangles as exported, a repeating texture's cuts
    // included: psxsplash sorts a triangle by its farthest corner, so a piece
    // reaching over such a cut would go behind the nearer triangle under it.
    std::vector<DecalSurface> surfaces;
    for (size_t i = 0; i < exporters.size(); i++) {
        ExpObject& e = exporters[i];
        if (!decals.empty() && !e.drawn.empty())
            surfaces.push_back(decalSurface(int(i), e.drawn, e.flat->localToWorld, decalExclusion(*e.obj)));
        std::vector<DecalTriangle>().swap(e.drawn);
    }
    std::map<std::string, PsxTexture*> cache;
    for (size_t di : decals) {
        ExpObject& e = exporters[di];
        const DecalComponent& d = *e.obj->decal;
        const std::string where = e.obj->name + ": decal ";
        if (e.obj->skin) {
            res.errors.push_back(where + "on a skinned mesh");
            continue;
        }
        if (d.texture.empty()) {
            res.warnings.push_back(where + "has no texture and draws nothing");
            continue;
        }
        const DecalBuild b = buildDecal(d, e.flat->worldPosition, e.flat->worldRotation, e.flat->lossyScale, surfaces);
        for (int x : b.excludedHit)
            res.warnings.push_back(where + "reaches " + exporters[size_t(x)].obj->name + ", which is " +
                                   decalExclusion(*exporters[size_t(x)].obj) + " and is not decalled");
        if (b.pieces.empty()) {
            res.warnings.push_back(where + "covers no triangles");
            continue;
        }
        // Gone with what it lies on, once all of that is.
        for (const DecalCoverage& c : b.covered) {
            const float from = exporters[size_t(c.object)].mc->lodHideFrom;
            if (from <= 0) {
                e.surfaceHideFrom = 0;
                break;
            }
            e.surfaceHideFrom = std::max(e.surfaceHideFrom, from);
        }
        PsxTexture* tex = nullptr;
        if (auto it = cache.find(d.texture); it != cache.end()) {
            tex = it->second;
        } else {
            try {
                const Image& img = imageFor(d.texture);
                textureStore.push_back(convertTexture(img, BitDepth::Bpp8, hasCutoutTexels(img)));
            } catch (const std::exception& ex) {
                res.errors.push_back(ex.what());
                continue;
            }
            textureStore.back().source = d.texture;
            tex = cache[d.texture] = &textureStore.back();
        }
        int texIndex = -1;
        for (size_t i = 0; i < e.textures.size(); i++)
            if (e.textures[i] == tex) texIndex = int(i);
        if (texIndex < 0) {
            texIndex = int(e.textures.size());
            e.textures.push_back(tex);
        }
        const Quat inv{-e.flat->worldRotation.x, -e.flat->worldRotation.y, -e.flat->worldRotation.z,
                       e.flat->worldRotation.w};
        for (const DecalPiece& p : b.pieces) {
            const Vec3 n = rotate(inv, p.worldNormal);
            PsxTri t{};
            for (int k = 0; k < 3; k++) {
                const DecalCorner& c = p.c[size_t(k)];
                t.v[k] = toPsxVertex(scale(c.local, e.flat->lossyScale), gte, n, c.uv, tex->width, tex->height,
                                     {c.color.x, c.color.y, c.color.z});
                e.triPositions.push_back(c.local);
            }
            t.textureIndex = texIndex;
            t.decal = true;
            e.tris.push_back(t);
        }
        // The object's AABB (the engine culls by it) takes the pieces in.
        Bounds bb = e.mesh->positions.empty() ? Bounds(b.pieces[0].c[0].local, Vec3{0, 0, 0}) : e.mesh->bounds();
        for (const DecalPiece& p : b.pieces)
            for (const DecalCorner& c : p.c) bb.encapsulate(c.local);
        e.pieceBounds = bb;
        if (e.tris.size() > 65535)
            res.errors.push_back(e.obj->name + ": " + std::to_string(e.tris.size()) +
                                 " triangles with its decal, more than 65535");
    }
}

template <typename ImageFor>
void prepareUi(const Scene& scene, const std::vector<UICanvas>& canvases, const fs::path& root, const VramSettings& vs,
               ImageFor& imageFor, std::deque<PsxTexture>& store, std::vector<std::vector<PsxTexture*>>& uiTextures,
               std::vector<std::vector<int>>& uiSheets, bool shareSheets, std::vector<FontSheet>& sheets,
               std::vector<std::array<int, 2>>& fontVram, std::map<std::string, int>& fontIndex, ExportResult& res) {
    if (canvases.size() > size_t(kUiMaxCanvases))
        res.errors.push_back(std::to_string(canvases.size()) + " UI canvases, psxsplash loads at most " +
                             std::to_string(kUiMaxCanvases));
    if (scene.fonts.size() > size_t(kUiMaxFonts))
        res.errors.push_back(std::to_string(scene.fonts.size()) + " UI fonts, psxsplash loads at most " +
                             std::to_string(kUiMaxFonts));
    // Fonts go in the column at x = 960 that the VRAM packer keeps free, above
    // psxsplash's own: the screen effects' dither masks (960..1007, rows
    // 456-463) and the system font (960, 464, 48 rows). A sheet must not cross
    // a texture page, so the column is two bins: rows 0-255 and 256-455. A
    // font's own palette (FontSheet::ownClut) takes the row below its sheet; a sheet
    // that ends on row 255 puts it on row 256 while the second bin is still
    // empty.
    struct Bin {
        int y, end;
    } bins[2] = {{0, 256}, {256, kScreenFxMaskY}};
    auto clash = [&](int x, int y, int w, int h) {
        auto hit = [&](int ax, int ay, int aw, int ah) {
            return ax < x + w && x < ax + aw && ay < y + h && y < ay + ah;
        };
        for (const auto& a : vs.prohibited)
            if (hit(a.x, a.y, a.w, a.h)) return true;
        if (hit(0, 0, vs.resolutionX, vs.resolutionY)) return true;
        return vs.verticalBuffering ? hit(0, 256, vs.resolutionX, vs.resolutionY)
                                    : hit(vs.resolutionX, 0, vs.resolutionX, vs.resolutionY);
    };
    for (size_t i = 0; i < scene.fonts.size() && i < size_t(kUiMaxFonts); i++) {
        const UIFont& f = scene.fonts[i];
        if (fontIndex.count(f.name)) {
            res.errors.push_back("two UI fonts are named '" + f.name + "'");
            continue;
        }
        try {
            sheets.push_back(buildFont(f, root));
        } catch (const std::exception& ex) {
            res.errors.push_back(ex.what());
            continue;
        }
        FontSheet& sh = sheets.back();
        res.warnings.insert(res.warnings.end(), sh.warnings.begin(), sh.warnings.end());
        bool placed = false;
        const int rows = sh.vramRows();
        for (Bin& b : bins) {
            const int end = sh.ownClut() && &b == &bins[0] && bins[1].y == bins[0].end ? b.end + 1 : b.end;
            if (b.y + rows <= end && !clash(960, b.y, 64, sh.height) &&
                !(sh.ownClut() && clash(960, b.y + sh.height, 16, 1))) {
                fontVram.push_back({960, b.y});
                b.y += rows;
                if (b.y > bins[1].y) bins[1].y = b.y;
                placed = true;
                break;
            }
        }
        if (!placed) {
            res.errors.push_back("font '" + f.name + "' (" + std::to_string(sh.height) +
                                 (sh.ownClut() ? " rows and one more for its palette" : " rows") +
                                 ") does not fit in the font column of VRAM");
            sheets.pop_back();
            continue;
        }
        fontIndex[f.name] = int(sheets.size());
    }

    int total = 0;
    for (size_t ci = 0; ci < canvases.size(); ci++) {
        const UICanvas& cv = canvases[ci];
        if (cv.elements.size() > 255)
            res.errors.push_back("canvas '" + cv.name + "' has " + std::to_string(cv.elements.size()) +
                                 " elements, the format stores at most 255");
        total += int(cv.elements.size());
        uiTextures[ci].assign(cv.elements.size(), nullptr);
        uiSheets[ci].assign(cv.elements.size(), -1);
        if (!cv.defaultFont.empty() && !fontIndex.count(cv.defaultFont))
            res.errors.push_back("canvas '" + cv.name + "': no UI font named '" + cv.defaultFont +
                                 "' (its default font)");
        for (size_t ei = 0; ei < cv.elements.size(); ei++) {
            const UIElement& e = cv.elements[ei];
            std::string where = "canvas '" + cv.name + "', element '" + e.name + "'";
            if (e.type == UIElementType::Text) {
                if (!e.font.empty() && !fontIndex.count(e.font))
                    res.errors.push_back(where + ": no UI font named '" + e.font + "'");
                // A blended text in a font with its own palette: STP on that
                // (entry 0, transparent, stays 0). The other fonts' white CLUT
                // is psxsplash's, which sets STP there itself. Opaque text in
                // the same font ignores STP.
                if (e.blend != UIBlend::Opaque)
                    if (const auto fi = fontIndex.find(effectiveFont(cv, e)); fi != fontIndex.end() && fi->second > 0) {
                        FontSheet& fs = sheets[size_t(fi->second - 1)];
                        if (fs.ownClut())
                            for (uint16_t& w : fs.clut)
                                if (w != 0) w |= 0x8000;
                    }
                if (e.text.size() > size_t(kUiTextMax))
                    res.warnings.push_back(where + ": text cut to " + std::to_string(kUiTextMax) + " bytes");
                for (unsigned char c : e.text)
                    if (c < 0x20 || c > 0x7E) {
                        res.warnings.push_back(where + ": psxsplash draws only ASCII 0x20-0x7E, other bytes as '?'");
                        break;
                    }
            }
            if (takesTexture(e) && !e.sheet.empty()) {
                // Sheet-backed: one cell of a scene sprite sheet. In a
                // splashpack it shares the sheet's texture (packed once, for the
                // sprite table); a loader pack has no sprite table, so there it
                // gets a copy of the sheet's texture of its own.
                const auto& ss = scene.spriteSheets;
                const auto it =
                    std::find_if(ss.begin(), ss.end(), [&](const SpriteSheet& s) { return s.name == e.sheet; });
                if (it == ss.end()) {
                    res.errors.push_back(where + ": no sprite sheet named '" + e.sheet + "'");
                    continue;
                }
                const SpriteSheet& sh = *it;
                const Image* img = nullptr;
                try {
                    img = &imageFor(sh.texture);
                } catch (const std::exception& ex) {
                    // The sprite sheet check reports a splashpack's sheet textures.
                    if (!shareSheets) res.errors.push_back(where + ": sprite sheet '" + sh.name + "': " + ex.what());
                    continue;
                }
                if (sh.cellW > 0 && sh.cellH > 0) {
                    const int cols = img->width / sh.cellW, rows = img->height / sh.cellH;
                    if (e.cell < 0 || e.cell >= cols * rows) {
                        res.errors.push_back(where + ": cell " + std::to_string(e.cell) + " is outside sprite sheet '" +
                                             sh.name + "', which has " + std::to_string(cols * rows) + " cells (0.." +
                                             std::to_string(cols * rows - 1) + ")");
                        continue;
                    }
                }
                if (e.type == UIElementType::Image && !e.anim.empty() &&
                    std::none_of(sh.anims.begin(), sh.anims.end(),
                                 [&](const SpriteAnim& a) { return a.name == e.anim; })) {
                    res.errors.push_back(where + ": sprite sheet '" + sh.name + "' has no animation named '" + e.anim +
                                         "'");
                    continue;
                }
                uiSheets[ci][ei] = int(it - ss.begin());
                if (!shareSheets) {
                    try {
                        store.push_back(convertTexture(*img, sh.bitDepth, true));
                    } catch (const std::exception& ex) {
                        res.errors.push_back(where + ": sprite sheet '" + sh.name + "': " + ex.what());
                        continue;
                    }
                    store.back().source = sh.texture;
                    if (e.blend != UIBlend::Opaque) setSemiTransparent(store.back());
                    uiTextures[ci][ei] = &store.back();
                }
                continue;
            }
            if (takesTexture(e)) {
                if (e.texture.empty()) {
                    // A Triangle without one is untextured.
                    if (e.type == UIElementType::Image) res.warnings.push_back(where + ": image has no texture");
                    continue;
                }
                try {
                    store.push_back(convertTexture(imageFor(e.texture), e.bitDepth, e.cutout));
                } catch (const std::exception& ex) {
                    res.errors.push_back(ex.what());
                    continue;
                }
                store.back().source = e.texture;
                // Blended: STP on its drawn texels (CLUT entries), so the
                // semi-transparent sprite blends them; the packer keeps it
                // apart from an opaque use of the same image.
                if (e.blend != UIBlend::Opaque) setSemiTransparent(store.back());
                uiTextures[ci][ei] = &store.back();
            }
            if (e.type == UIElementType::Line)
                for (int v : {e.from[0], e.from[1], e.to[0], e.to[1]})
                    if (v < -32768 || v > 32767) res.errors.push_back(where + ": line endpoint out of range");
        }
    }
    if (total > kUiMaxElements)
        res.errors.push_back(std::to_string(total) + " UI elements, psxsplash loads at most " +
                             std::to_string(kUiMaxElements));
}

// The 464-byte SPLASHPACKMemcard record: region[2], product[10], title[32]
// (zero padded), u8 frameCount, u8 0, u16 0, u16 clut[16], u8 pixels[3][128]
// (16x16 4bpp, top row first, low nibble = left pixel). Empty on errors.
template <typename ImageFor>
std::vector<uint8_t> memCardTable(const MemCardSettings& mc, ImageFor& imageFor, ExportResult& res) {
    checkMemCard(mc, res.errors, res.warnings);
    // The frames are quantised as one image stacked top to bottom, so they
    // share the one palette the record holds.
    const int frames = int(std::min(mc.icons.size(), kMemCardIconsMax));
    const int n = kMemCardIconSize;
    Image stack;
    stack.width = n;
    stack.height = n * frames;
    stack.pixels.resize(size_t(n) * size_t(stack.height));
    for (int f = 0; f < frames; f++) {
        const std::string& path = mc.icons[size_t(f)];
        try {
            const Image& img = imageFor(path);
            if (img.width != n || img.height != n) {
                res.errors.push_back("Memory card icon " + path + " is " + std::to_string(img.width) + "x" +
                                     std::to_string(img.height) + ", the BIOS icon is 16x16: resize it");
                continue;
            }
            // Image rows are bottom-up: frame f's top row r lands at stack row f*16 + r from the top.
            for (int r = 0; r < n; r++)
                for (int x = 0; x < n; x++) {
                    const Image::Px& p = img.pixels[size_t(n - 1 - r) * n + x];
                    stack.pixels[size_t(stack.height - 1 - (f * n + r)) * n + x] = p;
                }
        } catch (const std::exception& ex) {
            res.errors.push_back("Memory card icon: " + std::string(ex.what()) + ": pick an image that exists");
        }
    }
    if (!res.ok()) return {};

    BinWriter t;
    auto fixed = [&](const std::string& s, size_t len) {
        for (size_t i = 0; i < len; i++) t.u8(i < s.size() ? uint8_t(s[i] & 0x7f) : 0);
    };
    fixed(mc.region, kMemCardRegionLen);
    fixed(mc.product, kMemCardProductMax);
    fixed(mc.title, kMemCardTitleMax);
    t.u8(uint8_t(std::max(frames, 1)));
    t.u8(0);
    t.u16(0);
    PsxTexture icon;
    // Transparent texels take palette entry 0 (word 0, which the GPU skips),
    // and only when the icon has any; otherwise all 16 entries are colours.
    if (frames) icon = convertTexture(stack, BitDepth::Bpp4, hasCutoutTexels(stack));
    for (size_t i = 0; i < 16; i++) t.u16(i < icon.palette.size() ? icon.palette[i] : 0);
    for (int f = 0; f < int(kMemCardIconsMax); f++)
        for (int row = 0; row < n; row++)
            for (int g = 0; g < n / 4; g++) t.u16(f < frames ? icon.word(g, f * n + row) : 0);
    return t.data();
}

}  // namespace splashpack_detail

}  // namespace splash
