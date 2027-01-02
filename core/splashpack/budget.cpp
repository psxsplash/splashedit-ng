#include "splashpack/internal.hh"

namespace splash {

namespace splashpack_detail {

// Ordering table: the renderer uses a triangle's largest screen Z as its
// bucket and drops it once its nearest corner is at or past the table size, so
// the table is the far clip in GTE units (1 m = 4096 / gteScaling). The
// farthest a vertex can be from the camera is the diagonal of one box around
// every vertex and every place the camera can be: the player's camera point
// (`eyes`), `eyeAbove` over the highest surface (the player standing on it;
// psxsplash keeps the camera playerHeight over the floor), and cutscene camera
// keys (the camera moves along the lines between keys). A camera a script
// moves elsewhere is not known here. Fog culls past 20000 / density.
uint32_t orderingTableNeed(const Scene& scene, const std::vector<ExpObject>& objs, float gte,
                           const std::vector<Vec3>& eyes, float eyeAbove) {
    bool any = false;
    Vec3 mn{}, mx{};
    auto add = [&](const Vec3& p) {
        mn = any ? vmin(mn, p) : p;
        mx = any ? vmax(mx, p) : p;
        any = true;
    };
    for (const ExpObject& e : objs) {
        for (const Vec3& v : e.mesh->positions) add(e.flat->localToWorld.point(v));
        if (facingOf(*e.obj) == Facing::None) continue;
        const Bounds b = drawnBounds(e).second;
        add(b.min());
        add(b.max());
    }
    if (any && eyeAbove > 0) add(Vec3{mx.x, mx.y + eyeAbove, mx.z});
    for (const Vec3& p : eyes) add(p);
    for (const Cutscene& c : scene.cutscenes)
        for (const CutsceneTrack& t : c.tracks)
            if (t.type == TrackType::CameraPosition)
                for (const Keyframe& k : t.keyframes) add(Vec3{k.value[0], k.value[1], k.value[2]});
    Vec3 d = mx - mn;
    double far = std::sqrt(double(d.x) * d.x + double(d.y) * d.y + double(d.z) * d.z) * 4096.0 / gte;
    if (scene.settings.fog.enabled && scene.settings.fog.density > 0)
        far = std::min(far, 20000.0 / scene.settings.fog.density);
    // A streamed world is bigger than what the camera should see: drawing all
    // of it would need all of it loaded.
    if (scene.settings.streamWorld) far = std::min(far, double(kStreamDrawDistance));
    return uint32_t(std::clamp(std::ceil(far) + 1, double(kOtMin), double(kOtMax)));
}

// What a frame's palette cycling uploads take from the bump allocator at most: per cycled CLUT a
// 16-byte head (chain entry, GP0 A0h and its rectangle), the even-widened span of its ranges and
// a cache flush word (psxsplash PaletteCycler::emit).
uint32_t clutCycleBumpBytes(const VramLayout& vram) {
    uint32_t n = 0;
    for (const PsxTexture* t : vram.cluts) {
        if (t->cycles.empty()) continue;
        unsigned lo = 256, hi = 0;
        for (const ClutCycle& c : t->cycles) {
            lo = std::min<unsigned>(lo, c.first);
            hi = std::max<unsigned>(hi, unsigned(c.first) + c.count);
        }
        lo &= ~1u;
        hi = std::min<unsigned>((hi + 1) & ~1u, unsigned((t->palette.size() + 1) & ~size_t(1)));
        n += 16 + 4 * ((hi - lo) / 2 + 1);
    }
    return n;
}

// Bump allocator: every triangle in the scene drawn in one frame (textured and
// fogged ones take two fragments), the near-plane allowance, the dither TPage,
// and the UI with every text at its longest.
// Streamed objects count as the most of their triangles within the draw
// distance of one camera position (`streamTris`, whole regions, all around the
// camera), each at the costliest fragment size.
BumpNeed bumpAllocatorNeed(const Scene& scene, const std::vector<ExpObject>& objs, const std::vector<bool>& streamed,
                           uint64_t streamTris, const std::vector<UICanvas>& canvases, const VramLayout& vram,
                           const std::function<const FontSheet*(const std::string&)>& font) {
    // The edge fade draws the same second fragment as fog, fog on or off.
    const bool fog = scene.settings.fog.enabled || scene.settings.edgeFade;
    // The fog pass over a paletted cutout triangle with a fog mask CLUT (tri
    // flag 0x2) is the triangle again, textured, not an untextured one
    // (psxsplash Renderer::insertFogPass).
    auto fogBytes = [&](const ExpObject& e, const PsxTri& t) -> uint64_t {
        if (!fog) return 0;
        const PsxTexture* tex = e.finalTextures[size_t(t.textureIndex)];
        return foggedByMask(*tex, vram) ? kFragTexturedTri : kFragGouraudTri;
    };
    uint64_t n = kNearPlaneAllowance;
    // A shiny triangle draws its overlay (a textured triangle), and with a
    // half blend under fog a texture page before the fog pass; a scene with
    // any shine one more texture page a frame (psxsplash insertShinePass).
    bool anyShine = false, streamShine = false;
    // A semi-transparent triangle sets the additive blend back after it unless
    // that is its own, and an untextured one its blend before it (psxsplash
    // Renderer::emitTriangle). It has a fog pass at most as an opaque one does.
    uint64_t streamBlend = 0;
    auto blendBytes = [](const PsxTri& t) -> uint64_t {
        if (t.blend == Blend::Opaque) return 0;
        return ((t.blend != Blend::Add) + (t.textureIndex < 0)) * kFragTPage;
    };
    uint64_t streamFog = 0;
    auto shineBytes = [&](const ExpObject& e, const PsxTri& t) -> uint64_t {
        if (!t.shine || !e.shineTexture) return 0;
        const bool half = e.shine && e.shine->blend == ShineBlend::Half;
        return kFragTexturedTri + (fog && half && t.textureIndex >= 0 ? kFragTPage : 0);
    };
    n += sumDrawn(objs, [&](size_t i) {
        uint64_t bytes = 0;
        for (const PsxTri& t : objs[i].tris) {
            if (t.shine && objs[i].shineTexture) (streamed[i] ? streamShine : anyShine) = true;
            if (streamed[i]) {
                streamBlend = std::max(streamBlend, blendBytes(t));
                if (t.textureIndex >= 0) streamFog = std::max(streamFog, fogBytes(objs[i], t));
                continue;
            }
            bytes += (t.textureIndex < 0 ? kFragGouraudTri : kFragTexturedTri + fogBytes(objs[i], t)) +
                     shineBytes(objs[i], t) + blendBytes(t);
        }
        return bytes;
    });
    if (anyShine || streamShine) n += kFragTPage;
    if (fog) streamFog = std::max<uint64_t>(streamFog, kFragGouraudTri);
    n += streamTris * (kFragTexturedTri + streamFog + streamBlend + (streamShine ? kFragTexturedTri + kFragTPage : 0));
    const uint64_t world = n;
    n = kFragTPage;
    // A blended Box, Progress bar or Line sets its blend mode with a TPage per
    // primitive (psxsplash UISystem::insertBlendMode). An Image's sprite and
    // TPage (28) are less than its two triangles (80), so it counts as those.
    for (const UICanvas& cv : canvases)
        for (const UIElement& el : cv.elements) switch (el.type) {
                case UIElementType::Box:
                    n += kFragRect + (el.blend != UIBlend::Opaque ? kFragTPage : 0);
                    break;
                case UIElementType::Progress:
                    n += 2 * (kFragRect + (el.blend != UIBlend::Opaque ? kFragTPage : 0));
                    break;
                case UIElementType::Line:
                    n += kFragLine + (el.blend != UIBlend::Opaque ? kFragTPage : 0);
                    break;
                case UIElementType::Image:
                    n += 2 * kFragTexturedTri;
                    break;
                // Its draw mode goes in a TPage before it; gouraud or not can change from Lua.
                case UIElementType::Triangle:
                    n += (el.texture.empty() && el.sheet.empty() ? kFragGouraudTri : kFragTexturedTri) + kFragTPage;
                    break;
                case UIElementType::Text:
                    if (const std::string& name = effectiveFont(cv, el); !name.empty()) {
                        const FontSheet* sheet = font(name);
                        n += kFragTPage + uint64_t(kUiTextMax) * (sheet && sheet->cutsGlyphs() ? 2 : 1) * kFragSprite;
                    }
                    break;
            }
    return {world, n};
}

// The 2D layers and screen effects a frame can draw. Sprites: Lua's
// Sprite.Create makes up to SPRITE_MAX (128), each a TexturedQuad when flipped
// or scaled, and a TPage per (layer, sheet) bucket drawn, SPRITE_LAYERS (12) a
// sheet (psxsplash SpriteSystem::renderOT). The tilemap: a Sprite per non-empty
// cell under the screen and one TPage (TileSystem::renderOT). Screen effects,
// from Lua's Screen calls or a cutscene's screen tracks (ScreenFx::drawWorld,
// drawOverlayPasses): the letterbox's 2 rectangles; the fade's dithered sprite
// (TPage, 2 texture windows, Sprite) or its full pass (TPage, Rectangle); the
// subtract, add and flash passes; and the trail's TPage and Sprite per 64-pixel
// strip, or on the frame it turns on or off a MaskControl instead.
uint32_t screenLayersBumpBytes(const Scene& scene, bool lua, bool screenTracks) {
    constexpr uint64_t kSpriteMax = 128, kSpriteLayers = 12;
    uint64_t n = 0;
    if (lua && !scene.spriteSheets.empty())
        n += kSpriteMax * kFragTexturedQuad +
             std::min(kSpriteMax, kSpriteLayers * scene.spriteSheets.size()) * kFragTPage;
    if (scene.tilemap) {
        const Tilemap& tm = *scene.tilemap;
        const int ts = tilesetIndex(tm, scene.spriteSheets);
        if (ts >= 0) {
            const SpriteSheet& sheet = scene.spriteSheets[size_t(ts)];
            const int tw = std::clamp(sheet.cellW, 1, 255), th = std::clamp(sheet.cellH, 1, 255);
            // A screen span of W pixels at any scroll touches at most ceil((W - 1) / tile) + 1 tiles.
            const uint64_t cols = uint64_t(std::min(tm.width, (kScreenW - 2 + tw) / tw + 1));
            const uint64_t rows = uint64_t(std::min(tm.height, (kScreenH - 2 + th) / th + 1));
            const FlatTilemap ft = flattenTilemap(tm);
            uint64_t filled = 0;
            for (size_t c = 0; c < ft.cells.size(); c += 2) filled += ft.cells[c] != 0xFF;
            const uint64_t cells = std::min(cols * rows, filled);
            // From an odd texel a tile takes two sprites (psxsplash src/render/texrect.hh).
            if (cells > 0) n += cells * (tw & 1 ? 2 : 1) * kFragSprite + kFragTPage;
        }
    }
    if (lua || screenTracks) {
        const uint64_t strips = (kScreenW + 63) / 64;
        n += 2 * kFragRect + std::max(kFragTPage + kFragRect, kFragTPage + 2 * kFragTexWindow + kFragSprite) +
             3 * (kFragTPage + kFragRect) + std::max<uint64_t>(kFragMaskControl, strips * (kFragTPage + kFragSprite));
    }
    return uint32_t(std::min<uint64_t>(n, UINT32_MAX));
}

}  // namespace splashpack_detail

}  // namespace splash
