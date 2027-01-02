#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <stdexcept>

#include "stb_image.h"
#include "stb_image_write.h"
#include "texture/internal.hh"

namespace splash {

using namespace texture_detail;

Image loadImage(const std::filesystem::path& file) {
    const TextureSettings settings = loadTextureSettings(file);
    int w, h, n;
    unsigned char* data = stbi_load(file.string().c_str(), &w, &h, &n, 4);
    if (!data) throw std::runtime_error("cannot load image " + file.string() + ": " + stbi_failure_reason());
    applyTextureSettings(settings, data, size_t(w) * h);
    Image img;
    img.width = w;
    img.height = h;
    img.pixels.resize(size_t(w) * h);
    for (int y = 0; y < h; y++) {
        const unsigned char* row = data + size_t(h - 1 - y) * w * 4;
        for (int x = 0; x < w; x++) {
            const unsigned char* p = row + x * 4;
            img.pixels[size_t(y) * w + x] = {p[0] / 255.f, p[1] / 255.f, p[2] / 255.f, p[3] / 255.f};
        }
    }
    stbi_image_free(data);
    return img;
}

void savePng(const Image& img, const std::filesystem::path& file) {
    std::vector<unsigned char> rgba(size_t(img.width) * img.height * 4);
    for (int y = 0; y < img.height; y++)
        for (int x = 0; x < img.width; x++) {
            const auto& p = img.pixels[size_t(img.height - 1 - y) * img.width + x];
            unsigned char* o = &rgba[(size_t(y) * img.width + x) * 4];
            const float c[4] = {p.r, p.g, p.b, p.a};
            for (int k = 0; k < 4; k++) o[k] = (unsigned char)std::lround(std::clamp(c[k], 0.f, 1.f) * 255.f);
        }
    if (!stbi_write_png(file.string().c_str(), img.width, img.height, 4, rgba.data(), img.width * 4))
        throw std::runtime_error("cannot write " + file.string());
}

// The texels a texture draws: all, or with cutout those at or above the
// cutout alpha threshold.
static std::vector<bool> cutoutUse(const Image& img, bool cutout) {
    std::vector<bool> use(img.pixels.size());
    for (size_t i = 0; i < use.size(); i++) use[i] = !(cutout && img.pixels[i].a < kCutoutAlpha);
    return use;
}

bool hasCutoutTexels(const Image& img) {
    for (const Image::Px& p : img.pixels)
        if (p.a < kCutoutAlpha) return true;
    return false;
}

// Packs per-texel palette indices (bottom-up, -1 = transparent word 0) into
// t's 4 or 8 bpp image words, each index offset by `base`.
// VRAM words of a row. The last one may be part full.
static int wordsWide(int width, BitDepth depth) {
    return depth == BitDepth::Bpp4 ? (width + 3) / 4 : depth == BitDepth::Bpp8 ? (width + 1) / 2 : width;
}

static void packIndices(PsxTexture& t, const std::vector<int>& indices, int base) {
    t.imageData.assign(size_t(t.quantizedWidth) * t.height, 0);
    for (int y = 0; y < t.height; y++) {
        int row = t.height - y - 1;
        const int* idx = &indices[size_t(y) * t.width];
        // The texels past the edge, which fill the last word, repeat the last column.
        auto at = [&](int x) {
            x = std::min(x, t.width - 1);
            return idx[x] < 0 ? 0 : idx[x] + base;
        };
        for (int g = 0; g < t.quantizedWidth; g++) {
            uint16_t packed;
            if (t.bitDepth == BitDepth::Bpp8) {
                int b = g * 2;
                packed = uint16_t(((at(b + 1) & 0xFF) << 8) | (at(b) & 0xFF));
            } else {
                int b = g * 4;
                packed = uint16_t(((at(b + 3) & 0xF) << 12) | ((at(b + 2) & 0xF) << 8) | ((at(b + 1) & 0xF) << 4) |
                                  (at(b) & 0xF));
            }
            t.imageData[size_t(row) * t.quantizedWidth + g] = packed;
        }
    }
}

PsxTexture convertTexture(const Image& img, BitDepth depth, bool cutout, const std::vector<uint16_t>* fixedPalette) {
    PsxTexture t;
    t.bitDepth = depth;
    t.cutout = cutout;
    t.width = img.width;
    t.height = img.height;
    t.quantizedWidth = wordsWide(img.width, depth);
    auto opaque = [&](const Image::Px& p) { return !(cutout && p.a < kCutoutAlpha); };

    if (depth == BitDepth::Bpp16) {
        t.imageData.resize(size_t(t.quantizedWidth) * t.height);
        for (int y = 0; y < t.height; y++)
            for (int x = 0; x < t.width; x++) {
                const auto& p = img.pixels[size_t(t.height - y - 1) * t.width + x];
                t.imageData[size_t(y) * t.quantizedWidth + x] = opaque(p) ? opaqueWord(p.r, p.g, p.b) : 0;
            }
        t.hasPalette = false;
        return t;
    }

    if (!fixedPalette) return convertTexture(img, depth, cutout, buildPalette({&img}, depth, cutout));

    // The given words as they are, each texel on its nearest entry; indices are final.
    const int maxColors = depth == BitDepth::Bpp4 ? 16 : 256;
    if (fixedPalette->empty()) throw std::runtime_error("fixed palette is empty");
    if (int(fixedPalette->size()) > maxColors)
        throw std::runtime_error("fixed palette has " + std::to_string(fixedPalette->size()) +
                                 " colours, more than the " + std::to_string(maxColors) + " a " +
                                 std::to_string(depth == BitDepth::Bpp4 ? 4 : 8) + " bpp texture holds");
    t.hasPalette = true;
    t.palette = *fixedPalette;
    if (cutout) t.palette[0] = 0;
    std::vector<Lab> palLab;
    std::vector<int> entryOf;  // palLab index -> palette index
    for (size_t i = 0; i < t.palette.size(); i++) {
        if (t.palette[i] == 0) continue;  // the transparent word never stands for an opaque texel
        palLab.push_back(wordLab(t.palette[i]));
        entryOf.push_back(int(i));
    }
    if (palLab.empty()) throw std::runtime_error("fixed palette has no opaque colour");
    NearestSearch search(palLab);
    std::vector<int> indices(img.pixels.size(), -1);
    for (size_t i = 0; i < img.pixels.size(); i++) {
        if (!opaque(img.pixels[i])) continue;
        float bd;
        indices[i] = entryOf[size_t(search.find(oklab(img.pixels[i].r, img.pixels[i].g, img.pixels[i].b), bd))];
    }
    // Keep the CLUT a whole number of 4-word units, as buildPalette does.
    t.palette.resize((t.palette.size() + 3) / 4 * 4, 0);
    packIndices(t, indices, 0);
    return t;
}

std::vector<uint16_t> buildPalette(const std::vector<const Image*>& images, BitDepth depth, bool cutout) {
    std::vector<std::vector<bool>> uses(images.size());
    std::vector<QuantInput> in;
    for (size_t m = 0; m < images.size(); m++) {
        uses[m] = cutoutUse(*images[m], cutout);
        in.push_back({images[m], &uses[m]});
    }
    // With cutout, palette entry 0 is the transparent word and the opaque
    // texels share the rest.
    int maxColors = depth == BitDepth::Bpp4 ? 16 : 256;
    std::vector<uint16_t> colours = quantPalette(in, cutout ? maxColors - 1 : maxColors);
    std::vector<uint16_t> palette;
    if (cutout) palette.push_back(0);
    palette.insert(palette.end(), colours.begin(), colours.end());
    // Keep the CLUT a whole number of 4-word units, as the 2.4 writer did
    // (it appended 1..4 entries, even to an already aligned palette).
    palette.resize((palette.size() + 3) / 4 * 4, 0);
    return palette;
}

PsxTexture convertTexture(const Image& img, BitDepth depth, bool cutout, const std::vector<uint16_t>& palette) {
    PsxTexture t;
    t.bitDepth = depth;
    t.cutout = cutout;
    t.width = img.width;
    t.height = img.height;
    t.quantizedWidth = wordsWide(img.width, depth);
    int base = cutout ? 1 : 0;
    t.hasPalette = true;
    t.palette = palette;
    // The colours past the transparent entry, without the padding (word 0,
    // which no opaque colour is).
    size_t end = palette.size();
    while (end > size_t(base) && palette[end - 1] == 0) end--;
    std::vector<uint16_t> colours(palette.begin() + std::min(size_t(base), end), palette.begin() + end);
    const std::vector<int> indices = quantMap(img, cutoutUse(img, cutout), colours);
    packIndices(t, indices, base);
    return t;
}

bool hasStpColour(const PsxTexture& t) {
    return std::any_of(t.palette.begin(), t.palette.end(), [](uint16_t w) { return w > 0x8000; });
}

void unblendBlack(PsxTexture& t) {
    for (uint16_t& w : t.palette)
        if (w == 0x8000) w = 0x0001;
}

void setSemiTransparent(PsxTexture& t) {
    std::vector<uint16_t>& words = t.hasPalette ? t.palette : t.imageData;
    for (uint16_t& w : words)
        if (w != 0) w |= 0x8000;
    t.semiTransparent = true;
}

std::vector<std::string> paletteGroupMembers(const Scene& scene, const std::string& name, BitDepth depth, bool cutout,
                                             const std::function<std::optional<bool>(const std::string&)>& cutoutOf) {
    std::vector<std::string> members;
    if (name.empty() || depth == BitDepth::Bpp16) return members;
    for (const FlatObject& fo : flatten(scene)) {
        if (!fo.activeInHierarchy || !fo.object->mesh) continue;
        for (const Material& mat : fo.object->mesh->materials) {
            if (mat.texture.empty() || mat.paletteGroup != name || materialDepth(*fo.object->mesh, mat) != depth)
                continue;
            if (std::find(members.begin(), members.end(), mat.texture) != members.end()) continue;
            if (cutoutOf(mat.texture) == cutout) members.push_back(mat.texture);
        }
    }
    return members;
}

PaletteGroup paletteGroup(const Scene& scene, const std::string& name, BitDepth depth, bool cutout,
                          const ImageSource& image) {
    PaletteGroup g;
    g.members = paletteGroupMembers(scene, name, depth, cutout, [&](const std::string& p) -> std::optional<bool> {
        try {
            return hasCutoutTexels(image(p));
        } catch (const std::exception&) {
            return std::nullopt;
        }
    });
    std::vector<const Image*> images;
    for (const std::string& p : g.members) images.push_back(&image(p));
    if (!images.empty()) g.palette = buildPalette(images, depth, cutout);
    return g;
}

Image decodeTexture(const PsxTexture& t) {
    Image img;
    img.width = t.width;
    img.height = t.height;
    img.pixels.resize(size_t(t.width) * t.height);
    for (int row = 0; row < t.height; row++) {
        int y = t.height - row - 1;
        for (int x = 0; x < t.width; x++) {
            uint16_t w;
            if (t.bitDepth == BitDepth::Bpp16) {
                w = t.word(x, row);
            } else if (t.bitDepth == BitDepth::Bpp8) {
                w = t.palette[(t.word(x / 2, row) >> ((x & 1) * 8)) & 0xff];
            } else {
                w = t.palette[(t.word(x / 4, row) >> ((x & 3) * 4)) & 0xf];
            }
            float a = w == 0 ? 0.f : 1.f;
            img.pixels[size_t(y) * t.width + x] = {expand5(w & 31), expand5((w >> 5) & 31), expand5((w >> 10) & 31), a};
        }
    }
    return img;
}

TextureError measureTexture(const Image& source, const PsxTexture& t) {
    Image out = decodeTexture(t);
    int w = source.width, h = source.height;
    auto counted = [&](int i) { return !(t.cutout && source.pixels[size_t(i)].a < kCutoutAlpha); };
    auto blur = [&](const Image& im, int x, int y) {
        float r = 0, g = 0, b = 0;
        int n = 0;
        for (int dy = -1; dy <= 1; dy++)
            for (int dx = -1; dx <= 1; dx++) {
                int nx = x + dx, ny = y + dy;
                if (nx < 0 || ny < 0 || nx >= w || ny >= h || !counted(ny * w + nx)) continue;
                const auto& p = im.pixels[size_t(ny) * w + nx];
                r += p.r, g += p.g, b += p.b, n++;
            }
        return oklab(r / n, g / n, b / n);
    };
    auto dist = [](Lab p, Lab q) {
        return std::sqrt(double(p.l - q.l) * (p.l - q.l) + double(p.a - q.a) * (p.a - q.a) +
                         double(p.b - q.b) * (p.b - q.b));
    };
    TextureError e;
    double se = 0, de = 0, deb = 0;
    long n = 0;
    for (int y = 0; y < h; y++)
        for (int x = 0; x < w; x++) {
            int i = y * w + x;
            if (!counted(i)) continue;
            const auto& s = source.pixels[size_t(i)];
            const auto& o = out.pixels[size_t(i)];
            for (float d : {s.r - o.r, s.g - o.g, s.b - o.b}) se += double(d) * d * 255.0 * 255.0;
            de += dist(oklab(s.r, s.g, s.b), oklab(o.r, o.g, o.b));
            deb += dist(blur(source, x, y), blur(out, x, y));
            n++;
        }
    if (n) {
        double mse = se / (3.0 * n);
        e.psnr = mse > 0 ? 10.0 * std::log10(255.0 * 255.0 / mse) : 99.0;
        e.deltaE = 100.0 * de / n;
        e.deltaEBlur = 100.0 * deb / n;
    }
    if (t.bitDepth != BitDepth::Bpp16) {
        std::vector<bool> used(t.palette.size());
        int per = t.bitDepth == BitDepth::Bpp8 ? 2 : 4, bits = 16 / per;
        for (uint16_t word : t.imageData)
            for (int k = 0; k < per; k++) used[(word >> (k * bits)) & ((1 << bits) - 1)] = true;
        for (bool u : used) e.colorsUsed += u;
    }
    return e;
}

}  // namespace splash
