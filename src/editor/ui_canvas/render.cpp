#include <algorithm>
#include <cctype>
#include <climits>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <numeric>
#include <system_error>

#include "editor/document.hh"
#include "editor/ui_canvas.hh"
#include "editor/ui_canvas/internal.hh"
#include "font.hh"
#include "gpu_raster.hh"
#include "splashpack.hh"
#include "texture.hh"
#include "unitymath.hh"

namespace editor::uic {

using namespace detail;
using splash::UICanvas;
using splash::UIElement;
using splash::UIElementType;

#include "editor/ui_sysfont.inc"

// ---- Assets

struct Assets::Font {
    std::string key;
    splash::FontSheet sheet;
    std::string error;
};

Assets::Assets() = default;
Assets::~Assets() = default;

void Assets::refresh(const std::filesystem::path& root, unsigned assetsId) {
    if (root == m_root && assetsId == m_assetsId) return;
    m_root = root;
    m_assetsId = assetsId;
    m_textures.clear();
    m_fonts.clear();
}

const Assets::Texture& Assets::texture(const std::string& path, splash::BitDepth depth, bool cutout) {
    auto key = std::make_tuple(path, int(depth), cutout);
    auto it = m_textures.find(key);
    if (it != m_textures.end()) return it->second;
    Texture& t = m_textures[key];
    try {
        splash::PsxTexture p = splash::convertTexture(splash::loadImage(m_root / path), depth, cutout);
        t.width = p.width;
        t.height = p.height;
        t.words.resize(size_t(p.width) * size_t(p.height));
        for (int y = 0; y < p.height; y++)
            for (int x = 0; x < p.width; x++) {
                uint16_t w;
                if (p.bitDepth == splash::BitDepth::Bpp16)
                    w = p.word(x, y);
                else if (p.bitDepth == splash::BitDepth::Bpp8)
                    w = p.palette[(p.word(x / 2, y) >> ((x & 1) * 8)) & 0xff];
                else
                    w = p.palette[(p.word(x / 4, y) >> ((x & 3) * 4)) & 0xf];
                t.words[size_t(y) * size_t(p.width) + size_t(x)] = w;
            }
    } catch (const std::exception& ex) {
        t = Texture();
        t.error = ex.what();
    }
    return t;
}

const splash::FontSheet* Assets::font(const splash::Scene& scene, const std::string& name, std::string* error) {
    const splash::UIFont* def = nullptr;
    for (const splash::UIFont& f : scene.fonts)
        if (f.name == name) {
            def = &f;
            break;
        }
    if (!def) {
        if (error) *error = "no font named '" + name + "'";
        return nullptr;
    }
    std::string key = def->source + "|" + std::to_string(def->size) + "|" + def->bitmap + "|" +
                      std::to_string(def->glyphWidth) + "x" + std::to_string(def->glyphHeight) +
                      (def->monospace ? "|m" : "|g" + std::to_string(def->gap)) + (def->greyLevels ? "|grey" : "");
    for (int a : def->advances) key += "," + std::to_string(a);
    std::unique_ptr<Font>& slot = m_fonts[name];
    if (!slot || slot->key != key) {
        slot = std::make_unique<Font>();
        slot->key = key;
        try {
            slot->sheet = splash::buildFont(*def, m_root);
        } catch (const std::exception& ex) {
            slot->error = ex.what();
        }
    }
    if (!slot->error.empty()) {
        if (error) *error = slot->error;
        return nullptr;
    }
    return &slot->sheet;
}

// ---- Rendering

namespace {

uint8_t glyphChar(unsigned char c) { return (c < 32 || c > 127) ? uint8_t('?') : uint8_t(c); }

// One channel of a blend, B behind and F the element, clamped to 0..max: the
// math of psxsplash's uiblend::blendChannel (max 31 there, 5-bit channels).
int blendChannel(splash::UIBlend b, int back, int front, int max) {
    int r = front;
    switch (b) {
        case splash::UIBlend::Opaque:
            r = front;
            break;
        case splash::UIBlend::Half:
            r = (back + front) / 2;
            break;
        case splash::UIBlend::Add:
            r = back + front;
            break;
        case splash::UIBlend::Subtract:
            r = back - front;
            break;
        case splash::UIBlend::AddQuarter:
            r = back + front / 4;
            break;
    }
    return std::clamp(r, 0, max);
}

// An 8-bit channel as the GPU's 5-bit one shows: c5 widened to 8 bits.
uint32_t widen5(int c5) { return uint32_t((c5 << 3) | (c5 >> 2)); }

struct Frame {
    Screen s;
    std::vector<uint16_t> px;  // 15-bit colour
    // 0 = nothing drew; 1 = px holds what did; 2 = a blend over the backdrop,
    // whose colour (8 bits a channel, 0xAABBGGRR) is in `over`.
    std::vector<uint8_t> cov;
    std::vector<uint32_t> over;
    // What is behind the pixels nothing drew, for blends: `backdrop` (one
    // 0xAABBGGRR pixel each) or, without one, `background`.
    const std::vector<uint32_t>* backdrop = nullptr;
    uint32_t background = 0;
    // The blend put() draws with: the element's, for one that can blend.
    splash::UIBlend blend = splash::UIBlend::Opaque;
    // When set, blends over nothing drawn are not computed here: they are
    // handed out as layers (see BlendLayer), `depth` of them at each pixel.
    std::vector<BlendLayer>* layers = nullptr;
    std::vector<uint8_t> depth;
    void putLayer(size_t i, uint16_t c) {
        if (depth.empty()) depth.assign(px.size(), 0);
        const size_t at = size_t(depth[i]) * 4 + size_t(blend) - 1;
        if (depth[i] < 255) depth[i]++;
        while (layers->size() <= at) layers->push_back({splash::UIBlend(layers->size() % 4 + 1), {}});
        std::vector<uint32_t>& out = (*layers)[at].px;
        if (out.empty()) out.assign(px.size(), 0);
        uint32_t v = 0;
        for (int k = 0; k < 3; k++) {
            uint32_t ch = widen5((c >> (5 * k)) & 31);
            if (blend == splash::UIBlend::Half) ch /= 2;
            if (blend == splash::UIBlend::AddQuarter) ch /= 4;
            v |= ch << (8 * k);
        }
        out[i] = v | (blend == splash::UIBlend::Half ? 0x80000000u : 0xff000000u);
    }
    void put(int x, int y, uint16_t c) {
        if (x < 0 || y < 0 || x >= s.w || y >= s.h) return;
        const size_t i = size_t(y) * size_t(s.w) + size_t(x);
        if (blend == splash::UIBlend::Opaque) {
            px[i] = c;
            cov[i] = 1;
        } else if (cov[i] == 1) {
            // Over something drawn: the GPU's own 5-bit blend, exactly.
            int ch[3];
            for (int k = 0; k < 3; k++) ch[k] = blendChannel(blend, (px[i] >> (5 * k)) & 31, (c >> (5 * k)) & 31, 31);
            px[i] = uint16_t(ch[0] | (ch[1] << 5) | (ch[2] << 10));
        } else if (layers) {
            putLayer(i, c);
            cov[i] = 2;
        } else {
            // Over the backdrop the editor shows (not a PS1 frame): the same
            // math on 8-bit channels, the element's colour widened from 5 bits.
            if (over.empty()) over.assign(px.size(), 0);
            const uint32_t b = cov[i] == 2 ? over[i] : backdrop && i < backdrop->size() ? (*backdrop)[i] : background;
            uint32_t out = 0xff000000u;
            for (int k = 0; k < 3; k++)
                out |= uint32_t(blendChannel(blend, int((b >> (8 * k)) & 0xff), int(widen5((c >> (5 * k)) & 31)), 255))
                       << (8 * k);
            over[i] = out;
            cov[i] = 2;
        }
    }
    void fill(int x, int y, int w, int h, uint16_t c) {
        const int x0 = std::max(0, x), y0 = std::max(0, y), x1 = std::min(s.w, x + w), y1 = std::min(s.h, y + h);
        for (int yy = y0; yy < y1; yy++)
            for (int xx = x0; xx < x1; xx++) put(xx, yy, c);
    }
};

uint16_t pack5(int r, int g, int b) { return uint16_t((r & 31) | ((g & 31) << 5) | ((b & 31) << 10)); }
// A flat colour as the GPU stores it: 8-bit channels cut to 5 bits.
uint16_t flat(const std::array<float, 3>& c) { return pack5(byteOf(c[0]) >> 3, byteOf(c[1]) >> 3, byteOf(c[2]) >> 3); }
// A texel tinted by an 8-bit colour: texel * colour / 128, saturating.
uint16_t tint(uint16_t texel, const std::array<float, 3>& c) {
    int ch[3];
    for (int i = 0; i < 3; i++) ch[i] = std::min(31, (((texel >> (5 * i)) & 31) * byteOf(c[size_t(i)])) >> 7);
    return pack5(ch[0], ch[1], ch[2]);
}

void drawLine(Frame& f, int x0, int y0, int x1, int y1, uint16_t c) {
    const int dx = std::abs(x1 - x0), dy = -std::abs(y1 - y0), sx = x0 < x1 ? 1 : -1, sy = y0 < y1 ? 1 : -1;
    int err = dx + dy;
    // Long lines off screen: stop once both coordinates are hopelessly outside.
    for (int guard = 0; guard < 70000; guard++) {
        f.put(x0, y0, c);
        if (x0 == x1 && y0 == y1) break;
        const int e2 = 2 * err;
        if (e2 >= dy) err += dy, x0 += sx;
        if (e2 <= dx) err += dx, y0 += sy;
    }
}

void drawSystemText(Frame& f, int x, int y, const std::string& text, uint16_t col) {
    for (unsigned char raw : truncateBytes(text, kTextMax)) {
        const uint8_t ch = glyphChar(raw);
        if (ch != ' ') {
            const int idx = ch - 32, u = (idx % 32) * 8, v = (idx / 32) * 16;
            for (int gy = 0; gy < 16; gy++)
                for (int gx = 0; gx < 8; gx++)
                    if ((kSystemFont[(v + gy) * 32 + (u + gx) / 8] >> ((u + gx) & 7)) & 1) f.put(x + gx, y + gy, col);
        }
        x += 8;
    }
}

// Each texel is its palette entry tinted by the text colour, as the GPU draws it.
void drawFontText(Frame& f, int x, int y, const std::string& text, const splash::FontSheet& sh,
                  const std::array<float, 3>& color) {
    const int perRow = 256 / std::max(1, sh.glyphWidth);
    for (unsigned char raw : truncateBytes(text, kTextMax)) {
        const uint8_t ch = glyphChar(raw);
        const int idx = ch - 32;
        const int adv = sh.advances[size_t(idx)];
        if (ch != ' ') {
            const int u = (idx % perRow) * sh.glyphWidth, v = (idx / perRow) * sh.glyphHeight;
            const int w = (adv > 0 && adv < sh.glyphWidth) ? adv : sh.glyphWidth;
            for (int gy = 0; gy < sh.glyphHeight; gy++)
                for (int gx = 0; gx < w; gx++) {
                    const int tx = u + gx, ty = v + gy;
                    if (tx >= 256 || ty >= sh.height) continue;
                    const uint8_t t = sh.texels[size_t(ty) * 256 + size_t(tx)];
                    if (t) f.put(x + gx, y + gy, tint(sh.clut[t & 15], color));
                }
        }
        x += adv;
    }
}

// A triangle over its rect `r`, filled as the GPU does (core/gpu_raster): flat or
// gouraud, its texels affine and to the nearest. Drawn untextured when its
// texture or sheet cannot be read. The engine turns dithering off for it.
void drawTriangle(Frame& f, const splash::Scene& scene, Assets& assets, const UIElement& e, Rect r) {
    const auto p = splash::uiTrianglePoints(e, r.x, r.y, r.w, r.h);
    for (const auto& q : p)
        if (q[0] < -1024 || q[0] > 1023 || q[1] < -1024 || q[1] > 1023) return;
    const splash::SpriteSheet* sh = imageSheet(scene, e);
    const Assets::Texture* t = nullptr;
    if (sh && !sh->texture.empty() && sh->cellW > 0 && sh->cellH > 0)
        t = &assets.texture(sh->texture, sh->bitDepth, true);
    else if (e.sheet.empty() && !e.texture.empty())
        t = &assets.texture(e.texture, e.bitDepth, e.cutout);
    if (t && (!t->error.empty() || t->width <= 0 || t->height <= 0)) t = nullptr;
    int u0 = 0, v0 = 0, tw = t ? t->width : 1, th = t ? t->height : 1;
    if (t && sh) {
        const int cols = t->width / sh->cellW, rows = t->height / sh->cellH;
        if (e.cell < 0 || e.cell >= cols * rows) return;
        u0 = (e.cell % cols) * sh->cellW;
        v0 = (e.cell / cols) * sh->cellH;
        tw = sh->cellW;
        th = sh->cellH;
    }
    const auto uv = splash::uiTriangleDrawnTexels(e, r.w, r.h, tw, th);
    gpuraster::Point q[3];
    for (size_t i = 0; i < 3; i++) {
        uint8_t c[3];
        for (size_t k = 0; k < 3; k++) c[k] = splash::uiVertexColor(byteOf(e.color[k]), byteOf(e.vertexColors[i][k]));
        q[i] = {p[i][0], p[i][1], c[0], c[1], c[2], uv[i][0], uv[i][1]};
    }
    gpuraster::triangle(
        q[0], q[1], q[2], true, t != nullptr, f.s.w, f.s.h, [&](int x, int y, int cr, int cg, int cb, int u, int v) {
            if (!t) {
                f.put(x, y, pack5(cr >> 3, cg >> 3, cb >> 3));
                return;
            }
            u += u0, v += v0;
            if (u >= t->width || v >= t->height) {
                f.put(x, y, pack5(31, 0, 31));  // the atlas neighbour, not known here
                return;
            }
            const uint16_t w = t->words[size_t(v) * size_t(t->width) + size_t(u)];
            if (w)
                f.put(x, y,
                      pack5(std::min(31, ((w & 31) * cr) >> 7), std::min(31, (((w >> 5) & 31) * cg) >> 7),
                            std::min(31, (((w >> 10) & 31) * cb) >> 7)));
        });
}

// The tilemap layer (see render()); the tiles drawn, -1 for none.
int drawTilemap(Frame& f, const splash::Scene& scene, Assets& assets) {
    if (!scene.tilemap) return -1;
    const splash::Tilemap& t = *scene.tilemap;
    const int si = splash::tilesetIndex(t, scene.spriteSheets);
    if (si < 0) return -1;
    const splash::SpriteSheet& sh = scene.spriteSheets[size_t(si)];
    if (sh.texture.empty() || sh.cellW <= 0 || sh.cellH <= 0) return -1;
    // Cutout on, at the sheet's depth, as the export packs a sheet.
    const Assets::Texture& tex = assets.texture(sh.texture, sh.bitDepth, true);
    if (!tex.error.empty() || tex.width <= 0 || tex.height <= 0) return -1;
    const int tw = sh.cellW, th = sh.cellH, cols = tex.width / tw, cells = cols * (tex.height / th);
    // The cells under the screen, from the top left (view offset 0,0).
    const int x1 = std::min(t.width - 1, (f.s.w - 1) / tw), y1 = std::min(t.height - 1, (f.s.h - 1) / th);
    int n = 0;
    for (int ty = 0; ty <= y1; ty++)
        for (int tx = 0; tx <= x1; tx++) {
            const int b = t.at(tx, ty);
            if (b < 0 || b >= int(t.brushes.size())) continue;
            const int cell = t.brushes[size_t(b)].cell;
            if (cell < 0 || cell >= cells) continue;
            const int u0 = (cell % cols) * tw, v0 = (cell / cols) * th;
            for (int y = 0; y < th; y++)
                for (int x = 0; x < tw; x++) {
                    // Neutral 128 tint: the texel as it is.
                    const uint16_t w = tex.words[size_t(v0 + y) * size_t(tex.width) + size_t(u0 + x)];
                    if (w) f.put(tx * tw + x, ty * th + y, w);
                }
            n++;
        }
    return n;
}

}  // namespace

int textWidth(const splash::Scene& scene, Assets& assets, const std::string& font, const std::string& text) {
    const std::string t = truncateBytes(text, kTextMax);
    if (font.empty()) return int(t.size()) * 8;
    const splash::FontSheet* sh = assets.font(scene, font);
    if (!sh) return int(t.size()) * 8;
    int w = 0;
    for (unsigned char raw : t) w += sh->advances[size_t(glyphChar(raw) - 32)];
    return w;
}

std::vector<uint32_t> renderSample(const splash::Scene& scene, Assets& assets, const std::string& font,
                                   const std::string& text, uint32_t background, Screen* size) {
    // One text element on a canvas of its own, drawn the way render() draws the scene.
    splash::Scene one;
    one.fonts = scene.fonts;
    UICanvas cv;
    cv.name = "sample";
    UIElement e;
    e.type = UIElementType::Text;
    e.name = "sample";
    e.text = text;
    e.font = font;
    e.color = {1, 1, 1};
    const splash::FontSheet* sh = font.empty() ? nullptr : assets.font(scene, font);
    Screen s;
    s.w = std::max(1, textWidth(scene, assets, font, text));
    s.h = sh ? std::max(1, sh->glyphHeight) : 16;
    e.rect = {0, 0, s.w, s.h};
    cv.elements.push_back(std::move(e));
    one.canvases.push_back(std::move(cv));
    if (size) *size = s;
    return render(one, {true}, s, assets, background);
}

std::vector<uint32_t> render(const splash::Scene& scene, const std::vector<bool>& show, Screen s, Assets& assets,
                             uint32_t background, std::vector<uint8_t>* covered, int* tilemapTiles,
                             const std::vector<uint32_t>* backdrop, std::vector<BlendLayer>* layers) {
    Frame f{
        s, std::vector<uint16_t>(size_t(s.w) * size_t(s.h), 0), std::vector<uint8_t>(size_t(s.w) * size_t(s.h), 0), {}};
    f.backdrop = backdrop;
    f.background = background;
    f.layers = layers;
    // The renderer draws the tiles, then sprites, then the UI: the map is under every canvas.
    if (tilemapTiles) *tilemapTiles = drawTilemap(f, scene, assets);
    std::vector<int> order;
    for (int c = 0; c < int(scene.canvases.size()); c++)
        if (c < int(show.size()) && show[size_t(c)]) order.push_back(c);
    std::stable_sort(order.begin(), order.end(), [&](int a, int b) {
        return scene.canvases[size_t(a)].sortOrder < scene.canvases[size_t(b)].sortOrder;
    });
    struct Pending {
        int x, y;
        uint16_t col;
        const std::string* text;
    };
    std::vector<Pending> systemText;
    for (int c : order)
        for (const UIElement& e : scene.canvases[size_t(c)].elements) {
            if (!e.visible || !e.unknown.empty()) continue;
            const Rect r = drawn(e, s);
            // Every element draws with its blend but system-font text, which
            // psxsplash draws opaque. An image or font texel blends when the
            // export sets its STP, which it does on every drawn one.
            f.blend = splash::blendable(scene.canvases[size_t(c)], e) ? e.blend : splash::UIBlend::Opaque;
            switch (e.type) {
                case UIElementType::Box:
                    f.fill(r.x, r.y, r.w, r.h, flat(e.color));
                    break;
                case UIElementType::Progress: {
                    f.fill(r.x, r.y, r.w, r.h, flat(e.background));
                    const int fillW = clampi(int(uint8_t(e.value)) * r.w / 100, 0, r.w);
                    if (fillW > 0) f.fill(r.x, r.y, fillW, r.h, flat(e.color));
                    break;
                }
                case UIElementType::Line:
                    drawLine(f, int16_t(e.from[0]), int16_t(e.from[1]), int16_t(e.to[0]), int16_t(e.to[1]),
                             flat(e.color));
                    break;
                case UIElementType::Image: {
                    // A sheet-backed image shows one cell of its sheet's texture
                    // (at the sheet's bit depth, cutout on, as the export packs it).
                    const splash::SpriteSheet* sh = imageSheet(scene, e);
                    if (!e.sheet.empty() && (!sh || sh->texture.empty() || sh->cellW <= 0 || sh->cellH <= 0)) break;
                    if (e.sheet.empty() && e.texture.empty()) break;
                    const Assets::Texture& t = sh ? assets.texture(sh->texture, sh->bitDepth, true)
                                                  : assets.texture(e.texture, e.bitDepth, e.cutout);
                    if (!t.error.empty() || t.width <= 0 || t.height <= 0) break;
                    int u0 = 0, v0 = 0, tw = t.width, th = t.height;
                    if (sh) {
                        const int cols = t.width / sh->cellW, rows = t.height / sh->cellH;
                        if (e.cell < 0 || e.cell >= cols * rows) break;
                        u0 = (e.cell % cols) * sh->cellW;
                        v0 = (e.cell / cols) * sh->cellH;
                        tw = sh->cellW;
                        th = sh->cellH;
                    }
                    if (r.w <= 0 || r.h <= 0) break;
                    // The texel each column (row) shows, as psxsplash#135 draws it.
                    // At 1:1 a sprite: one texel per pixel. Scaled, two triangles
                    // whose UVs run from the first texel to one past the last below
                    // 2x, to the last itself from 2x up; the GPU interpolates them
                    // across the n pixels and rounds to nearest, a half up
                    // (core/gpu_raster's lerp), which is the identity at 1:1 too.
                    // Not modelled: an atlas UV of 255 keeps the inclusive end.
                    auto texels = [](int size, int n) {
                        std::vector<int> out(size_t(n), 0);
                        const int64_t span = n < 2 * size ? size : size - 1;
                        for (int i = 0; i < n; i++)
                            out[size_t(i)] = std::min(size - 1, int((2 * i * span + n) / (2 * n)));
                        return out;
                    };
                    const std::vector<int> us = texels(tw, r.w), vs = texels(th, r.h);
                    for (int y = 0; y < r.h; y++)
                        for (int x = 0; x < r.w; x++) {
                            const int u = u0 + us[size_t(x)], v = v0 + vs[size_t(y)];
                            const uint16_t w = t.words[size_t(v) * size_t(t.width) + size_t(u)];
                            if (w) f.put(r.x + x, r.y + y, tint(w, e.color));
                        }
                    break;
                }
                case UIElementType::Triangle:
                    drawTriangle(f, scene, assets, e, r);
                    break;
                case UIElementType::Text: {
                    const std::string& font = splash::effectiveFont(scene.canvases[size_t(c)], e);
                    const int x = textLeft(e, s, textWidth(scene, assets, font, e.text));
                    if (font.empty()) {
                        systemText.push_back({x, r.y, flat(e.color), &e.text});
                    } else if (const splash::FontSheet* sh = assets.font(scene, font)) {
                        drawFontText(f, x, r.y, e.text, *sh, e.color);
                    }
                    break;
                }
            }
        }
    // System-font text goes out after the ordering table, queued from the
    // front-most element back, so the back-most one ends up on top.
    f.blend = splash::UIBlend::Opaque;
    for (auto it = systemText.rbegin(); it != systemText.rend(); ++it)
        drawSystemText(f, it->x, it->y, *it->text, it->col);

    std::vector<uint32_t> out(f.px.size(), background);
    for (size_t i = 0; i < f.px.size(); i++) {
        if (!f.cov[i]) continue;
        if (f.cov[i] == 2) {
            if (!layers) out[i] = f.over[i];
            f.cov[i] = 1;
            continue;
        }
        const uint16_t w = f.px[i];
        out[i] = 0xff000000u | (widen5((w >> 10) & 31) << 16) | (widen5((w >> 5) & 31) << 8) | widen5(w & 31);
    }
    if (covered) *covered = std::move(f.cov);
    return out;
}

}  // namespace editor::uic
