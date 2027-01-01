// Terrain as psxsplash draws it: the grid's heights, colours and layers in
// chunks of 16x16 cells, from which the console builds polygons around the
// camera (psxsplash src/mesh/terrain.hh has the format and how it is drawn).
#include "splashpack/baked/stages.hh"
#include "splashpack/internal.hh"

namespace splash {

namespace splashpack_detail {

namespace {

constexpr int kChunkCells = 16, kChunkSide = 17, kLevels = 5;
constexpr size_t kChunkBytes = 1044, kLayerBytes = 40, kRecordBytes = 40;
constexpr int kMinDetailCells = 12, kMaxDetailCells = 64;
constexpr float kMaxUnits = 7.7f;  // a side, in GTE units: 16 bits hold 8 from the camera
constexpr float kMaxAspect = 16;   // kTerrainMaxAspect

std::string metres(float m) {
    char b[32];
    std::snprintf(b, sizeof b, "%.3g m", double(m));
    return b;
}

using Rgb = std::array<uint8_t, 3>;

// At most 256 colours for the samples, and each sample's index: the colours
// themselves when there are no more, else boxes of them cut at the middle of
// their widest channel.
std::vector<Rgb> paletteFor(const std::vector<Rgb>& samples, std::vector<uint8_t>& index) {
    std::map<Rgb, uint32_t> counts;
    for (const Rgb& c : samples) counts[c]++;
    std::vector<std::vector<Rgb>> boxes(1);
    for (const auto& [c, n] : counts) boxes[0].push_back(c);
    auto widest = [](const std::vector<Rgb>& box, int* channel) {
        int best = 0;
        for (size_t k = 0; k < 3; k++) {
            const auto [lo, hi] =
                std::minmax_element(box.begin(), box.end(), [&](const Rgb& a, const Rgb& b) { return a[k] < b[k]; });
            if (const int w = (*hi)[k] - (*lo)[k]; w > best) best = w, *channel = int(k);
        }
        return best;
    };
    while (boxes.size() < 256) {
        size_t pick = 0;
        int width = 0, channel = 0;
        for (size_t i = 0; i < boxes.size(); i++) {
            int ch = 0;
            if (const int w = widest(boxes[i], &ch); w > width) width = w, channel = ch, pick = i;
        }
        if (width == 0) break;
        std::vector<Rgb>& box = boxes[pick];
        std::sort(box.begin(), box.end(), [&](const Rgb& a, const Rgb& b) {
            return std::tie(a[size_t(channel)], a) < std::tie(b[size_t(channel)], b);
        });
        uint64_t total = 0, half = 0;
        for (const Rgb& c : box) total += counts[c];
        size_t cut = 0;
        while (cut + 1 < box.size() - 1 && half + counts[box[cut]] <= total / 2) half += counts[box[cut++]];
        cut = std::max<size_t>(cut, 1);
        std::vector<Rgb> rest(box.begin() + long(cut), box.end());
        box.resize(cut);
        boxes.push_back(std::move(rest));
    }
    std::vector<Rgb> palette;
    std::map<Rgb, uint8_t> at;
    for (const std::vector<Rgb>& box : boxes) {
        uint64_t sum[3] = {}, n = 0;
        for (const Rgb& c : box) {
            const uint64_t k = counts[c];
            for (size_t i = 0; i < 3; i++) sum[i] += k * c[i];
            n += k;
            at[c] = uint8_t(palette.size());
        }
        n = std::max<uint64_t>(n, 1);
        palette.push_back(
            {uint8_t((sum[0] + n / 2) / n), uint8_t((sum[1] + n / 2) / n), uint8_t((sum[2] + n / 2) / n)});
    }
    index.clear();
    for (const Rgb& c : samples) index.push_back(at[c]);
    return palette;
}

int chunksOf(const HeightmapOut& h) { return h.cells / kChunkCells; }

}  // namespace

std::string heightmapProblem(const ExpObject& e, const TerrainComponent& t, float gte) {
    if (t.resolution != kChunkCells && t.resolution % (2 * kChunkCells))
        return "its resolution is not 16 or a multiple of 32";
    if (t.tileCells > kChunkCells || (t.tileCells & (t.tileCells - 1)))
        return "its textures repeat every " + std::to_string(t.tileCells) + " cells, not 1, 2, 4, 8 or 16";
    const Quat q = e.flat->worldRotation;
    if (std::fabs(q.x) > 1e-4f || std::fabs(q.y) > 1e-4f || std::fabs(q.z) > 1e-4f) return "it is rotated";
    const Vec3 s = e.flat->lossyScale;
    if (!(s.x > 0) || !(s.y > 0) || !(s.z > 0)) return "its scale is not above 0";
    const float sizeX = t.sizeX * s.x, sizeZ = t.sizeZ * s.z, longer = std::max(sizeX, sizeZ),
                shorter = std::min(sizeX, sizeZ);
    if (longer > kMaxUnits * gte)
        return "it is " + metres(longer) + " long and " + metres(kMaxUnits * gte) +
               " is the most at the scene's GTE scaling";
    if (shorter < longer / kMaxAspect) return "one side is over 16 times as long as the other";
    if (shorter / float(t.resolution) < 1.01f * gte / 4096)
        return "its cells are smaller than the console can place, " + metres(gte / 4096);
    if (e.obj->spawnPool > 0) return "it is a spawn pool";
    if (e.dynamicLit) return "runtime lights reach it (set its Runtime lighting to Off to bake them out)";
    if (e.shine) return "it shines";
    for (const Material& m : e.mc->materials)
        if (m.blend != Blend::Opaque) return "it has a semi-transparent layer";
    return {};
}

void buildHeightmap(ExpObject& e, const TerrainComponent& t, float gte, const std::vector<Color>& colours) {
    auto out = std::make_shared<HeightmapOut>();
    HeightmapOut& h = *out;
    const Vec3 s = e.flat->lossyScale;
    h.cells = t.resolution;
    h.originX = toWorldFixed12(-t.sizeX * 0.5f * s.x / gte);
    h.originZ = toWorldFixed12(-t.sizeZ * 0.5f * s.z / gte);
    h.cellX = int32_t(std::lround(double(t.sizeX) * s.x / t.resolution / gte * 4096.0 * 65536.0));
    h.cellZ = int32_t(std::lround(double(t.sizeZ) * s.z / t.resolution / gte * 4096.0 * 65536.0));
    for (float y : t.heights) h.heights.push_back(toPsxCoord(-y * s.y, gte));
    std::vector<Rgb> rgb;
    for (const Color& c : colours) rgb.push_back({colorToPsx(c.r), colorToPsx(c.g), colorToPsx(c.b)});
    const std::vector<Rgb> palette = paletteFor(rgb, h.colours);
    const size_t layers = std::clamp<size_t>(e.mc->materials.size(), 1, size_t(kTerrainMaxLayers));
    for (size_t i = 0; i < layers; i++) {
        const Material& mat = e.mc->materials[i];
        HeightmapOut::Layer l;
        if (!mat.texture.empty())
            for (size_t k = 0; k < e.textures.size() && l.texture < 0; k++)
                if (e.textures[k]->source == mat.texture && e.textures[k]->bitDepth == materialDepth(*e.mc, mat) &&
                    e.textures[k]->paletteGroup == materialPaletteGroup(*e.mc, mat))
                    l.texture = int(k);
        for (size_t k = 0; k < palette.size(); k++)
            for (size_t c = 0; c < 3; c++)
                l.palette[k][c] = l.texture < 0
                                      ? uint8_t(std::clamp(std::lround(palette[k][c] * mat.color[c]), 0L, 255L))
                                      : palette[k][c];
        h.layer.push_back(l);
    }
    for (uint8_t l : t.cellLayers) h.layers.push_back(uint8_t(std::min<size_t>(l, layers - 1)));
    while ((1 << h.tileShift) < t.tileCells) h.tileShift++;
    h.lodCells = std::clamp(t.detailCells, kMinDetailCells, kMaxDetailCells);
    // The most patches of 16 quads a view takes at a radius of 12 cells
    // (views_fit_the_budget in psxsplash tests/host/test_terrain.cpp), and more
    // as the radius grows, up to the engine's list (Renderer::kMaxTerrainPatches).
    const bool square = std::fabs(double(h.cellX) / h.cellZ - 1) < 0.01;
    const int patches = h.cells <= 128 || (h.cells % 64 == 0 && square) ? 62 : 96;
    h.maxQuads = std::min(h.cells * h.cells, 16 * std::min(128, patches * h.lodCells / kMinDetailCells));
    // Over this the engine lowers the detail, for the frame rate; the views
    // that need more all the same are few.
    h.quadBudget = std::min(h.maxQuads, 16 * 50 * h.lodCells / kMinDetailCells);
    // What decals lie on: the triangles drawn at full detail.
    const Mesh& m = *e.mesh;
    for (const auto& tri : m.submeshes)
        for (size_t i = 0; i + 2 < tri.size(); i += 3) {
            DecalTriangle d;
            for (size_t k = 0; k < 3; k++) {
                const size_t v = size_t(tri[i + k]);
                d.p[k] = m.positions[v];
                d.color[k] = {colours[v].r, colours[v].g, colours[v].b};
            }
            e.drawn.push_back(d);
        }
    e.heightmap = std::move(out);
}

size_t heightmapBytes(const HeightmapOut& h) {
    const size_t chunks = size_t(chunksOf(h)) * size_t(chunksOf(h));
    return kRecordBytes + h.layer.size() * (kLayerBytes + 256 * 4) + chunks * (4 + kChunkBytes);
}

namespace baked_export {

void writeTerrains(BakedExport& bk) {
    if (!bk.hasHeightmaps) return;
    BinWriter& w = bk.w;
    w.align4();
    const size_t start = w.pos();
    w.patchU32(bk.terrainTableOffsetPos, uint32_t(start));
    std::vector<std::pair<size_t, const ExpObject*>> maps;
    for (size_t i = 0; i < bk.exporters.size(); i++)
        if (bk.exporters[i].heightmap) maps.push_back({i, &bk.exporters[i]});
    w.u16(uint16_t(maps.size()));
    w.u16(0);
    std::vector<size_t> offsets;
    for (const auto& [object, e] : maps) {
        const HeightmapOut& h = *e->heightmap;
        const auto [lo, hi] = std::minmax_element(h.heights.begin(), h.heights.end());
        w.u16(uint16_t(object));
        w.u8(uint8_t(chunksOf(h)));
        w.u8(uint8_t(chunksOf(h)));
        w.i32(h.originX);
        w.i32(h.originZ);
        w.i32(h.cellX);
        w.i32(h.cellZ);
        w.i16(*lo);
        w.i16(*hi);
        int root = 16;
        while (h.cells % (root * 4)) root /= 2;
        w.u8(uint8_t(root));
        w.u8(uint8_t(h.tileShift));
        w.u8(uint8_t(h.layer.size()));
        w.u8(uint8_t(h.lodCells));
        w.u16(uint16_t(h.quadBudget));
        w.u16(0);
        offsets.push_back(w.pos());
        w.u32(0);
        w.u32(0);
    }
    for (size_t mi = 0; mi < maps.size(); mi++) {
        const ExpObject& e = *maps[mi].second;
        const HeightmapOut& h = *e.heightmap;
        const int chunks = chunksOf(h), side = h.cells + 1;
        w.patchU32(offsets[mi] + 4, uint32_t(w.pos()));
        size_t colours = w.pos() + h.layer.size() * kLayerBytes;
        for (const HeightmapOut::Layer& l : h.layer) {
            uint16_t tpage = 0, clut = 0;
            int u = 0, v = 0, du = 0, dv = 0;
            if (l.texture >= 0) {
                const PsxTexture& tex = *e.finalTextures[size_t(l.texture)];
                const int mode = tex.bitDepth == BitDepth::Bpp4 ? 0 : tex.bitDepth == BitDepth::Bpp8 ? 1 : 2;
                // Bit 5: the additive blend every world triangle leaves behind.
                tpage = uint16_t((tex.texpageX & 0xF) | ((tex.texpageY & 1) << 4) | 0x20 | (mode << 7) | 0x200);
                clut = uint16_t((tex.clutPackingX & 0x3F) | (tex.clutPackingY << 6));
                // The texture's V runs up, along +Z; its rows run down.
                u = tex.packingX * (mode == 0 ? 4 : mode == 1 ? 2 : 1);
                v = tex.packingY + tex.height - 1;
                du = tex.width - 1;
                dv = -(tex.height - 1);
            }
            w.u16(tpage);
            w.u16(clut);
            w.u32(uint32_t(colours));
            // Textured, with transparent texels fog leaves alone (Tri flag 2), moved by the object's UV offset.
            const PsxTexture* tex = l.texture < 0 ? nullptr : e.finalTextures[size_t(l.texture)];
            w.u8(!tex ? 0
                      : uint8_t(1 | (foggedByMask(*tex, bk.vram) ? 2 : 0) |
                                (e.mc->uvOffsetMaterial == l.texture ? 4 : 0)));
            w.u8(0);
            for (int k = 0; k < kLevels; k++) {
                w.u8(uint8_t(u));
                w.u8(uint8_t(v));
                w.i16(int16_t(du));
                w.i16(int16_t(dv));
            }
            colours += 256 * 4;
        }
        for (const HeightmapOut::Layer& l : h.layer)
            for (const Rgb& c : l.palette) w.u32(uint32_t(c[0]) | uint32_t(c[1]) << 8 | uint32_t(c[2]) << 16);
        w.patchU32(offsets[mi], uint32_t(w.pos()));
        const size_t first = w.pos() + size_t(chunks * chunks) * 4;
        for (int k = 0; k < chunks * chunks; k++) w.u32(uint32_t(first + size_t(k) * kChunkBytes));
        for (int cz = 0; cz < chunks; cz++)
            for (int cx = 0; cx < chunks; cx++) {
                auto sample = [&](int x, int z) {
                    return size_t((cz * kChunkCells + z) * side + cx * kChunkCells + x);
                };
                int16_t lo = 32767, hi = -32768;
                for (int z = 0; z < kChunkSide; z++)
                    for (int x = 0; x < kChunkSide; x++) {
                        lo = std::min(lo, h.heights[sample(x, z)]);
                        hi = std::max(hi, h.heights[sample(x, z)]);
                    }
                w.i16(lo);
                w.i16(hi);
                for (int z = 0; z < kChunkSide; z++)
                    for (int x = 0; x < kChunkSide; x++) w.i16(h.heights[sample(x, z)]);
                for (int z = 0; z < kChunkSide; z++)
                    for (int x = 0; x < kChunkSide; x++) w.u8(h.colours[sample(x, z)]);
                // A nibble per cell, then per block of 2, 4, 8 and 16 cells
                // the layer most of its cells have (the lowest on a tie).
                for (int level = 0; level < kLevels; level++) {
                    const int n = kChunkCells >> level, block = 1 << level;
                    std::vector<uint8_t> nibbles;
                    for (int z = 0; z < n; z++)
                        for (int x = 0; x < n; x++) {
                            std::array<int, 16> count{};
                            for (int j = 0; j < block; j++)
                                for (int i = 0; i < block; i++)
                                    count[h.layers[size_t((cz * kChunkCells + z * block + j) * h.cells +
                                                          cx * kChunkCells + x * block + i)]]++;
                            nibbles.push_back(uint8_t(std::max_element(count.begin(), count.end()) - count.begin()));
                        }
                    for (size_t k = 0; k < nibbles.size(); k += 2)
                        w.u8(uint8_t(nibbles[k] | (k + 1 < nibbles.size() ? nibbles[k + 1] << 4 : 0)));
                }
                w.u16(0);
            }
        bk.res.stats.terrains.push_back(
            {e.obj->name, h.cells, uint32_t(heightmapBytes(h)), h.maxQuads, int(e.flat - bk.flat.data())});
    }
}

}  // namespace baked_export

}  // namespace splashpack_detail

}  // namespace splash
