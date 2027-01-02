#include "splashpack/internal.hh"

namespace splash {

namespace splashpack_detail {

// Elements of a type this build does not know are left out.
void stripUnknownElements(std::vector<UICanvas>& canvases, ExportResult& res) {
    for (UICanvas& cv : canvases)
        for (auto it = cv.elements.begin(); it != cv.elements.end();)
            if (it->unknown.empty()) {
                ++it;
            } else {
                res.warnings.push_back("canvas '" + cv.name + "': element '" + it->name +
                                       "' has a type this build does not export");
                it = cv.elements.erase(it);
            }
}

uint8_t rgbByte(float c) { return uiColorByte(c); }

BakedAxis bakeAxis(float amin, float amax, int pos, int size, int res) {
    BakedAxis b;
    b.amin = uint8_t(clampv(roundToInt(amin * 255.f), 0, 255));
    b.amax = uint8_t(clampv(roundToInt(amax * 255.f), 0, 255));
    if (amin == amax) b.amax = b.amin;
    int errMin = roundToInt(amin * float(res)) - ((b.amin * res) >> 8);
    int errMax = roundToInt(amax * float(res)) - ((b.amax * res) >> 8);
    b.pos = int16_t(clampv(pos + errMin, -32768, 32767));
    b.size = int16_t(clampv(b.amin == b.amax ? size : size + errMax - errMin, -32768, 32767));
    return b;
}

void writeUi(BinWriter& w, size_t tableOffsetPos, const std::vector<UICanvas>& canvases,
             const std::vector<std::vector<PsxTexture*>>& uiTextures, const std::vector<FontSheet>& sheets,
             const std::vector<std::array<int, 2>>& fontVram, const std::map<std::string, int>& fontIndex,
             const VramSettings& vs, const std::vector<std::vector<int>>& uiSheets,
             const std::vector<SpriteSheet>& spriteSheets, const std::vector<PsxTexture*>& spriteTextures,
             const std::vector<uint32_t>* fontDataOffsets) {
    w.align4();
    w.patchU32(tableOffsetPos, uint32_t(w.pos()));
    // Font descriptors (112 bytes). In a splashpack the pixels are in the
    // .vram file (offset 0); a loader pack carries them at fontDataOffsets.
    for (size_t i = 0; i < sheets.size(); i++) {
        w.u8(uint8_t(sheets[i].glyphWidth));
        w.u8(uint8_t(sheets[i].glyphHeight));
        w.u16(uint16_t(fontVram[i][0]));
        w.u16(uint16_t(fontVram[i][1]));
        w.u16(uint16_t(sheets[i].height));
        w.u32(fontDataOffsets ? fontDataOffsets->at(i) : 0);
        w.u32(uint32_t(sheets[i].vramBytes().size()));
        w.bytes(sheets[i].advances.data(), 96);
    }
    // Canvas descriptors (12 bytes).
    std::vector<size_t> dataPos, namePos;
    std::vector<std::string> names;
    for (const UICanvas& cv : canvases) {
        names.push_back(truncateUtf16(cv.name, 24));
        dataPos.push_back(w.pos());
        w.u32(0);
        w.u8(uint8_t(names.back().size()));
        w.u8(uint8_t(cv.sortOrder));
        w.u8(uint8_t(cv.elements.size()));
        w.u8(cv.visible ? 1 : 0);
        namePos.push_back(w.pos());
        w.u32(0);
    }
    // Element records (48 bytes), then that canvas's strings.
    for (size_t ci = 0; ci < canvases.size(); ci++) {
        const UICanvas& cv = canvases[ci];
        if (cv.elements.empty()) continue;
        w.align4();
        w.patchU32(dataPos[ci], uint32_t(w.pos()));
        std::vector<std::pair<size_t, std::string>> strings;
        std::vector<std::pair<size_t, size_t>> triangles;  // where the record's offset goes, the element
        // The texture an Image or Triangle draws: its own, or its sheet's.
        auto textureOf = [&](size_t ei) -> const PsxTexture* {
            const int si = uiSheets[ci][ei];
            if (uiTextures[ci][ei]) return uiTextures[ci][ei];
            return si >= 0 && size_t(si) < spriteTextures.size() ? spriteTextures[size_t(si)] : nullptr;
        };
        // An Image's animation: its index in the sprite table + 1, and bit 7 when it
        // plays from the start. A loader pack has no sprite table.
        auto animByte = [&](const UIElement& e, int sheet) -> uint8_t {
            if (e.type != UIElementType::Image || e.anim.empty() || sheet < 0 || fontDataOffsets) return 0;
            size_t index = 1;
            for (int i = 0; i < sheet; i++) index += spriteSheets[size_t(i)].anims.size();
            for (const SpriteAnim& a : spriteSheets[size_t(sheet)].anims) {
                if (a.name == e.anim) return uint8_t(index | (e.animAtStart ? 0x80 : 0));
                index++;
            }
            return 0;
        };
        for (size_t ei = 0; ei < cv.elements.size(); ei++) {
            const UIElement& e = cv.elements[ei];
            std::string name = truncateUtf16(e.name, 24);
            w.u8(uint8_t(e.type));
            // Flags: bit 0 visible, bits 1-3 the blend code (psxsplash
            // src/ui/uiblend.hh). System-font text cannot blend and carries 0.
            const uint8_t blend = blendable(cv, e) ? uint8_t(e.blend) : 0;
            w.u8(uint8_t((e.visible ? 1 : 0) | (blend << 1)));
            w.u8(uint8_t(name.size()));
            w.u8(animByte(e, uiSheets[ci][ei]));
            strings.push_back({w.pos(), name});
            w.u32(0);
            BakedAxis bx{}, by{};
            if (e.type == UIElementType::Line) {
                // Lines draw at their endpoints; the layout fields are unused.
                w.i16(int16_t(e.from[0]));
                w.i16(int16_t(e.from[1]));
                w.i16(int16_t(e.to[0]));
                w.i16(int16_t(e.to[1]));
                w.u32(0);
            } else {
                bx = bakeAxis(e.anchorMin[0], e.anchorMax[0], e.rect[0], e.rect[2], vs.resolutionX);
                by = bakeAxis(e.anchorMin[1], e.anchorMax[1], e.rect[1], e.rect[3], vs.resolutionY);
                w.i16(bx.pos);
                w.i16(by.pos);
                w.i16(bx.size);
                w.i16(by.size);
                w.u8(bx.amin);
                w.u8(by.amin);
                w.u8(bx.amax);
                w.u8(by.amax);
            }
            for (float c : e.color) w.u8(rgbByte(c));
            w.u8(0);
            size_t typeStart = w.pos();
            switch (e.type) {
                case UIElementType::Image: {
                    const int si = uiSheets[ci][ei];
                    if (const PsxTexture* t = textureOf(ei)) {
                        int expander = 16 / int(t->bitDepth);
                        const int baseU = t->packingX * expander, baseV = t->packingY;
                        int u0 = baseU, v0 = baseV, u1 = baseU + t->width - 1, v1 = baseV + t->height - 1;
                        const SpriteSheet* sh = si >= 0 ? &spriteSheets[size_t(si)] : nullptr;
                        const int cols = sh ? t->width / sh->cellW : 0;
                        if (sh) {
                            // One cell of the sheet, its last texel inclusive; the grid
                            // after it lets UI.SetFrame/GetFrame step through the cells
                            // (uisystem.cpp recovers the cell from u0/v0).
                            u0 = baseU + (e.cell % cols) * sh->cellW;
                            v0 = baseV + (e.cell / cols) * sh->cellH;
                            u1 = u0 + sh->cellW - 1;
                            v1 = v0 + sh->cellH - 1;
                        }
                        w.u8(t->texpageX);
                        w.u8(t->texpageY);
                        w.u16(t->clutPackingX);
                        w.u16(t->clutPackingY);
                        w.u8(uint8_t(u0));
                        w.u8(uint8_t(v0));
                        w.u8(uint8_t(u1));
                        w.u8(uint8_t(v1));
                        w.u8(t->bitDepth == BitDepth::Bpp4 ? 0 : t->bitDepth == BitDepth::Bpp8 ? 1 : 2);
                        if (sh) {
                            w.u8(uint8_t(sh->cellW));
                            w.u8(uint8_t(sh->cellH));
                            w.u8(uint8_t(cols));
                            w.u8(uint8_t(baseU));
                            w.u8(uint8_t(baseV));
                        }
                    }
                    break;
                }
                case UIElementType::Progress:
                    for (float c : e.background) w.u8(rgbByte(c));
                    w.u8(uint8_t(e.value));
                    break;
                case UIElementType::Text:
                    if (const std::string& font = effectiveFont(cv, e); !font.empty())
                        w.u8(uint8_t(fontIndex.at(font)));
                    else
                        w.u8(0);
                    w.u8(uint8_t(e.align));
                    break;
                case UIElementType::Line:
                    w.i16(int16_t(e.from[0]));
                    w.i16(int16_t(e.from[1]));
                    w.i16(int16_t(e.to[0]));
                    w.i16(int16_t(e.to[1]));
                    break;
                case UIElementType::Triangle:
                    triangles.push_back({w.pos(), ei});
                    w.u32(0);
                    break;
                default:
                    break;
            }
            while (w.pos() < typeStart + 16) w.u8(0);
            std::string text = e.type == UIElementType::Text ? truncateBytes(e.text, kUiTextMax) : "";
            if (!text.empty()) strings.push_back({w.pos(), text});
            w.u32(0);
            w.u32(0);
        }
        // Triangle records (36 bytes, psxsplash src/ui/uitriangle.hh UITriangleData).
        for (const auto& [at, ei] : triangles) {
            const UIElement& e = cv.elements[ei];
            const PsxTexture* t = textureOf(ei);
            w.align4();
            w.patchU32(at, uint32_t(w.pos()));
            for (const auto& p : e.points)
                for (float f : p) w.i16(int16_t(uiFraction12(f)));
            for (const auto& c : e.vertexColors)
                for (float v : c) w.u8(rgbByte(v));
            UiTexels uv;
            int u0 = 0, v0 = 0;
            if (t) {
                int tw = t->width, th = t->height;
                u0 = t->packingX * (16 / int(t->bitDepth));
                v0 = t->packingY;
                if (const int si = uiSheets[ci][ei]; si >= 0) {
                    const SpriteSheet& sh = spriteSheets[size_t(si)];
                    const int cols = t->width / sh.cellW;
                    u0 += (e.cell % cols) * sh.cellW;
                    v0 += (e.cell / cols) * sh.cellH;
                    tw = sh.cellW;
                    th = sh.cellH;
                }
                uv = uiTriangleTexels(e, tw, th);
            }
            uint8_t flags = t ? 1 : 0;  // bit 0: textured; bits 1-6: u, v of each point at the texture's far edge
            for (size_t k = 0; k < 6; k++)
                if (uv.end[k / 2][k % 2]) flags |= uint8_t(2u << k);
            w.u8(flags);
            w.u8(t ? t->texpageX : 0);
            w.u8(t ? t->texpageY : 0);
            w.u16(t ? t->clutPackingX : 0);
            w.u16(t ? t->clutPackingY : 0);
            w.u8(!t || t->bitDepth == BitDepth::Bpp4 ? 0 : t->bitDepth == BitDepth::Bpp8 ? 1 : 2);
            for (const auto& p : uv.at) {
                w.u8(uint8_t(u0 + p[0]));
                w.u8(uint8_t(v0 + p[1]));
            }
            w.u8(0);
        }
        for (auto& [at, str] : strings) {
            w.patchU32(at, uint32_t(w.pos()));
            w.bytes(str);
            w.u8(0);
        }
    }
    for (size_t ci = 0; ci < canvases.size(); ci++) {
        w.patchU32(namePos[ci], uint32_t(w.pos()));
        w.bytes(names[ci]);
        w.u8(0);
    }
}

}  // namespace splashpack_detail

}  // namespace splash
