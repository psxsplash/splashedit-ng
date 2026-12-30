#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <functional>
#include <system_error>

#include "disc.hh"
#include "unity_import_internal.h"

namespace splash::unity {

// ---- UI ----

namespace detail {

V2 v2Of(const YNode& n, float x, float y) { return {float(n["x"].num(x)), float(n["y"].num(y))}; }
// Mathf.RoundToInt: to the nearest, halves to even.
int roundEven(float f) { return int(std::nearbyint(double(f))); }

}  // namespace detail

namespace {
// Mathf.Approximately.
bool approx(float a, float b) {
    return std::fabs(b - a) < std::max(1e-6f * std::max(std::fabs(a), std::fabs(b)), 1.401298e-45f * 8);
}
}  // namespace

void bakeLayout(const YNode& rt, float scaleX, float scaleY, UIElement& e) {
    // Unity's RectTransform defaults.
    const V2 aMin = v2Of(rt["m_AnchorMin"], 0.5f, 0.5f), aMax = v2Of(rt["m_AnchorMax"], 0.5f, 0.5f);
    const V2 pos = v2Of(rt["m_AnchoredPosition"], 0, 0), size = v2Of(rt["m_SizeDelta"], 100, 100);
    const V2 pivot = v2Of(rt["m_Pivot"], 0.5f, 0.5f);
    // Top-down anchors: the byte the exporter writes is round(a * 255) of these.
    e.anchorMin = {aMin.x, 1.f - aMax.y};
    e.anchorMax = {aMax.x, 1.f - aMin.y};
    if (approx(aMin.x, aMax.x) && approx(aMin.y, aMax.y)) {
        // One anchor point: anchoredPosition is the pivot's offset from it.
        float px = pos.x * scaleX, py = -pos.y * scaleY;
        const float pw = size.x * scaleX, ph = size.y * scaleY;  // rect.size = sizeDelta here
        px -= pivot.x * pw;
        py -= (1.f - pivot.y) * ph;
        e.rect = {roundEven(px), roundEven(py), std::max(1, roundEven(pw)), std::max(1, roundEven(ph))};
    } else {
        // Stretched: RectTransform.offsetMin/offsetMax, then the insets.
        const V2 offMin{pos.x - size.x * pivot.x, pos.y - size.y * pivot.y};
        const V2 offMax{pos.x + size.x * (1.f - pivot.x), pos.y + size.y * (1.f - pivot.y)};
        const float left = offMin.x * scaleX, right = offMax.x * scaleX;
        const float top = -offMax.y * scaleY, bottom = -offMin.y * scaleY;
        e.rect = {roundEven(left), roundEven(top), roundEven(right - left), roundEven(bottom - top)};
    }
}

namespace detail {

namespace {
std::string uniqueName(const std::string& want, const std::function<bool(const std::string&)>& taken) {
    std::string n = want;
    for (int k = 2; taken(n); ++k) n = want + "_" + std::to_string(k);
    return n;
}
// Unity's byte[] fields: two hex digits a byte.
std::vector<int> hexBytes(std::string_view hex) {
    std::vector<int> out;
    for (size_t i = 0; i + 2 <= hex.size(); i += 2) {
        char* end = nullptr;
        const std::string two(hex.substr(i, 2));
        const long v = std::strtol(two.c_str(), &end, 16);
        if (!end || *end) break;
        out.push_back(int(v));
    }
    return out;
}
BitDepth depthOf(long long bpp) {
    return bpp == 4 ? BitDepth::Bpp4 : bpp == 15 || bpp == 16 ? BitDepth::Bpp16 : BitDepth::Bpp8;
}
}  // namespace

// PSXFontAsset: its fontTexture bitmap (256 wide, glyph cells from 0x20, ink
// = alpha above 0.5, as PSXFontAsset.ConvertTo4BPP reads it) and its stored
// advance widths: what the exporter packs. The source TTF/OTF it was made
// from is not used (a UIFont is either a bitmap or a TTF).
std::string Importer::fontOf(const YNode& refNode, const std::string& path) {
    const Ref r = refOf(refNode);
    if (r.null()) return {};
    const std::string asset = m_index.path(r.guid);
    if (auto it = m_fonts.find(r.guid); it != m_fonts.end()) return it->second;
    m_fonts[r.guid] = "";  // tried once per scene
    const YNode* b = assetBody(r, "PSXFontAsset");
    if (!b) {
        item(ReportItem::Missing, path,
             "font (guid " + r.guid + ") is not in the project; its text uses the system font");
        return {};
    }
    const fs::path tex = m_index.file(refOf((*b)["fontTexture"]).guid);
    std::error_code ec;
    if (tex.empty() || !fs::is_regular_file(tex, ec)) {
        item(ReportItem::Missing, path,
             "font " + asset + " has no bitmap (fontTexture); its text uses the system font");
        return {};
    }
    UIFont f;
    f.name = uniqueName((*b)["m_Name"].str().empty() ? fs::path(asset).stem().string() : (*b)["m_Name"].str(),
                        [&](const std::string& n) {
                            return std::any_of(m_out->fonts.begin(), m_out->fonts.end(),
                                               [&](const UIFont& x) { return x.name == n; });
                        });
    f.glyphWidth = int((*b)["glyphWidth"].integer(8));
    f.glyphHeight = int((*b)["glyphHeight"].integer(16));
    // The bitmap as the exporter samples it: 256 texels wide, rows from the
    // top, anything past the source's edge empty.
    try {
        const Image img = loadImage(tex);
        if (img.width == 256) {
            f.bitmap = copyAsset(tex, "fonts", nullptr);
        } else {
            const int perRow = std::max(1, 256 / std::max(1, f.glyphWidth));
            const int h = (95 + perRow - 1) / perRow * std::max(1, f.glyphHeight);
            Image out;
            out.width = 256;
            out.height = h;
            out.pixels.assign(size_t(256 * h), Image::Px{0, 0, 0, 0});
            for (int y = 0; y < h && y < img.height; ++y)
                for (int x = 0; x < 256 && x < img.width; ++x)
                    out.pixels[size_t((h - 1 - y) * 256 + x)] =
                        img.pixels[size_t((img.height - 1 - y) * img.width + x)];
            fs::create_directories(m_dest / "fonts", ec);
            std::string rel = "fonts/" + safeStem(tex.stem().string()) + "_256.png";
            for (int n = 2; m_taken.count(rel); ++n)
                rel = "fonts/" + safeStem(tex.stem().string()) + "_256_" + std::to_string(n) + ".png";
            savePng(out, m_dest / fromUtf8(rel));
            m_taken.insert(rel);
            f.bitmap = rel;
            item(ReportItem::Changed, path,
                 "font " + asset + ": its bitmap is " + std::to_string(img.width) +
                     " pixels wide; saved 256 wide as the exporter reads it");
        }
    } catch (const std::exception& e) {
        item(ReportItem::Missing, path,
             "font " + asset + ": its bitmap cannot be read (" + e.what() + "); its text uses the system font");
        return {};
    }
    // PSXUIExporter: the stored widths, else the cell width for every character.
    const std::vector<int> adv = hexBytes((*b)["storedAdvanceWidths"].str());
    if (adv.size() >= 96)
        f.advances.assign(adv.begin(), adv.begin() + 96);
    else
        f.advances.assign(96, f.glyphWidth);
    m_out->fonts.push_back(f);
    return m_fonts[r.guid] = f.name;
}

// PSXSpriteSheet: added to the scene the first time something uses it (a
// PSXSprite, a PSXUISprite, the tilemap's tileset), as the exporter packs it.
std::string Importer::sheetOf(const YNode& refNode, const std::string& path, int* cells) {
    if (cells) *cells = 0;
    const Ref r = refOf(refNode);
    if (r.null()) return {};
    const std::string asset = m_index.path(r.guid);
    if (auto it = m_sheets.find(r.guid); it != m_sheets.end()) {
        if (cells) *cells = m_sheetCells[r.guid];
        return it->second;
    }
    m_sheets[r.guid] = "";
    const YNode* b = assetBody(r, "PSXSpriteSheet");
    if (!b) {
        item(ReportItem::Missing, path, "sprite sheet (guid " + r.guid + ") is not in the project");
        return {};
    }
    SpriteSheet sh;
    const YNode* nm = b->find("sheetName");
    const std::string want = nm ? nm->str() : std::string("sheet");
    sh.name = uniqueName(want, [&](const std::string& n) {
        return std::any_of(m_out->spriteSheets.begin(), m_out->spriteSheets.end(),
                           [&](const SpriteSheet& x) { return x.name == n; });
    });
    if (sh.name != want)
        item(ReportItem::Changed, path,
             "sprite sheet " + asset + " is named " + sh.name + ": another sheet of this scene is named " + want);
    const Ref tex = refOf((*b)["sourceTexture"]);
    if (tex.null()) {
        item(ReportItem::LeftOut, path, "sprite sheet " + asset + " has no texture, so there is nothing to pack");
        return {};
    }
    sh.texture = textureOf(tex, path);
    if (sh.texture.empty()) return {};
    sh.bitDepth = depthOf((*b)["bitDepth"].integer(4));
    sh.cellW = std::max(1, int((*b)["cellWidth"].integer(16)));
    sh.cellH = std::max(1, int((*b)["cellHeight"].integer(16)));
    for (const YNode& a : (*b)["animations"].seq) {
        SpriteAnim an;
        if (const YNode* n = a.find("animationName")) an.name = n->str();
        an.firstFrame = int(a["firstFrame"].integer(0));
        an.frameCount = int(a["frameCount"].integer(1));
        an.frameDuration = int(a["frameDuration"].integer(6));
        an.loop = a["loop"].flag(true);
        sh.anims.push_back(an);
    }
    int count = 0;
    try {
        const Image img = loadImage(m_dest / fromUtf8(sh.texture));
        count = std::max(1, img.width / sh.cellW) * std::max(1, img.height / sh.cellH);
    } catch (const std::exception&) {
    }
    m_sheetCells[r.guid] = count;
    if (cells) *cells = count;
    m_out->spriteSheets.push_back(sh);
    return m_sheets[r.guid] = sh.name;
}

// One UI element, as PSXUIExporter.CollectAllElementsInHierarchyOrder takes
// it: the first of Sprite, Image, Box, Line, Text, ProgressBar on the object.
std::optional<UIElement> Importer::elementOf(const UObj& o, const std::string& path, float scaleX, float scaleY,
                                             bool& usesCanvasFont) {
    static const char* const order[] = {"PSXUISprite", "PSXUIImage", "PSXUIBox",
                                        "PSXUILine",   "PSXUIText",  "PSXUIProgressBar"};
    const UComp* pick = nullptr;
    int rank = 99;
    for (const UComp& c : o.comps)
        for (int k = 0; k < 6; ++k)
            if (c.classId == 114 && c.cls == order[k] && k < rank) {
                rank = k;
                pick = &c;
            }
    if (!pick) return std::nullopt;
    for (const UComp& c : o.comps)
        if (&c != pick && c.classId == 114 && isUiClass(c.cls))
            item(ReportItem::LeftOut, path,
                 c.cls + " beside a " + pick->cls + ": Unity exports one UI element per object, the " + pick->cls);
    if (!o.rect) {
        item(ReportItem::LeftOut, path, pick->cls + " without a RectTransform: Unity does not export it either");
        return std::nullopt;
    }
    const YNode& b = *pick->body;
    auto col = [&](const char* key, std::array<float, 4> def) {
        const auto c = colorOf(b[key], def);
        return std::array<float, 3>{c[0], c[1], c[2]};
    };
    auto str = [&](const char* key, const char* def) {
        const YNode* n = b.find(key);
        return n ? n->str() : std::string(def);
    };
    UIElement e;
    bakeLayout(*o.rect, scaleX, scaleY, e);
    e.visible = b["startVisible"].flag(true);
    const std::string& cls = pick->cls;
    if (cls == "PSXUISprite") {
        e.type = UIElementType::Image;
        e.name = str("elementName", "sprite");
        e.color = col("tint", {0.5f, 0.5f, 0.5f, 1});
        int cells = 0;
        e.sheet = sheetOf(b["sheet"], path, &cells);
        // PSXUISprite.ResolvedCell: clamped into the sheet.
        const int cell = int(b["cell"].integer(0));
        e.cell = e.sheet.empty() ? 0 : cells > 0 ? std::clamp(cell, 0, cells - 1) : std::max(0, cell);
        if (refOf(b["sheet"]).null())
            item(ReportItem::LeftOut, path,
                 "PSXUISprite without a sheet: it draws nothing recognisable in Unity's export either");
    } else if (cls == "PSXUIImage") {
        e.type = UIElementType::Image;
        e.name = str("elementName", "image");
        e.color = col("tintColor", {1, 1, 1, 1});
        e.texture = textureOf(refOf(b["sourceTexture"]), path);
        e.bitDepth = depthOf(b["bitDepth"].integer(8));
        e.cutout = false;  // PSXTexture2D.CreateFromTexture2D's default for UI images
    } else if (cls == "PSXUIBox") {
        e.type = UIElementType::Box;
        e.name = str("elementName", "box");
        e.color = col("boxColor", {0, 0, 0, 1});
    } else if (cls == "PSXUILine") {
        e.type = UIElementType::Line;
        e.name = str("elementName", "line");
        e.color = col("lineColor", {0, 0, 0, 1});
        // The exporter stores each endpoint coordinate as a byte.
        const V2 p1 = v2Of(b["point1"], 0, 0), p2 = v2Of(b["point2"], 0, 0);
        e.from = {int(uint8_t(roundEven(p1.x))), int(uint8_t(roundEven(p1.y)))};
        e.to = {int(uint8_t(roundEven(p2.x))), int(uint8_t(roundEven(p2.y)))};
    } else if (cls == "PSXUIText") {
        e.type = UIElementType::Text;
        e.name = str("elementName", "text");
        e.color = col("textColor", {1, 1, 1, 1});
        e.text = str("defaultText", "");
        if (!refOf(b["fontOverride"]).null())
            e.font = fontOf(b["fontOverride"], path);
        else
            usesCanvasFont = true;
    } else {
        e.type = UIElementType::Progress;
        e.name = str("elementName", "progress");
        e.color = col("fillColor", {0, 1, 0, 1});
        e.background = col("backgroundColor", {0.2f, 0.2f, 0.2f, 1});
        e.value = std::clamp(int(b["initialValue"].integer(0)), 0, 100);
    }
    return e;
}

// A PSXCanvas: its settings, and every UI element below it depth-first in
// sibling order, inactive objects too (PSXUIExporter.CollectCanvasesInternal).
// Scale: the PS1 resolution over the canvas RectTransform's size.
void Importer::convertCanvas(int idx, const std::string& path, std::vector<Object>* hoisted) {
    const UObj& c = m_objs[size_t(idx)];
    const UComp* pc = nullptr;
    for (const UComp& k : c.comps)
        if (k.classId == 114 && k.cls == "PSXCanvas") pc = &k;
    if (!pc) return;
    const YNode& b = *pc->body;
    UICanvas cv;
    const YNode* nm = b.find("canvasName");
    cv.name = nm ? nm->str() : std::string("canvas");
    cv.visible = b["startVisible"].flag(true);
    cv.sortOrder = std::clamp(int(b["sortOrder"].integer(0)), 0, 255);
    float cw = 320, ch = 240;
    if (c.rect) {
        const V2 sd = v2Of((*c.rect)["m_SizeDelta"], 320, 240);
        if (sd.x > 0) cw = sd.x;
        if (sd.y > 0) ch = sd.y;
    }
    const float sx = 320.f / cw, sy = 240.f / ch;
    bool usesDefault = false;
    std::function<void(int, const std::string&)> walk = [&](int i, const std::string& p) {
        for (int k : m_objs[size_t(i)].children) {
            const UObj& o = m_objs[size_t(k)];
            const std::string op = p + "/" + o.name;
            if (!o.rect) {
                // A 3D object under the canvas: converted where the canvas was.
                if (hoisted) {
                    const size_t before = hoisted->size();
                    convertObject(k, p, *hoisted);
                    bool on = true;
                    for (int a = i; a >= 0 && a != idx; a = m_objs[size_t(a)].parent)
                        on = on && m_objs[size_t(a)].active;
                    if (hoisted->size() > before && !on) hoisted->back().active = false;
                    item(ReportItem::Changed, op,
                         "a 3D object under the canvas " + path +
                             ": placed where the canvas was, without the UI objects' transforms");
                } else {
                    item(ReportItem::LeftOut, op, "a 3D object in a loading screen prefab: only its canvas is used");
                }
                continue;
            }
            bool uses = false;
            if (std::optional<UIElement> e = elementOf(o, op, sx, sy, uses)) {
                cv.elements.push_back(std::move(*e));
                usesDefault = usesDefault || uses;
            }
            std::vector<std::string> other;
            for (const UComp& k2 : o.comps) {
                if (k2.classId == 222 || k2.classId == 223 || k2.classId == 225 ||
                    (k2.classId == 114 && isUiClass(k2.cls)))
                    continue;
                if (k2.classId == 114 && k2.cls == "PSXCanvas") {
                    other.push_back("a PSXCanvas inside the canvas " + cv.name +
                                    " (its elements are in that canvas, as Unity exports them)");
                    continue;
                }
                const char* n = builtinClassName(k2.classId);
                other.push_back(k2.classId == 114
                                    ? (k2.cls.empty() ? std::string("a script whose class is unknown") : k2.cls)
                                : n ? std::string(n)
                                    : "Unity component #" + std::to_string(k2.classId));
            }
            if (!other.empty()) {
                std::string list;
                for (const std::string& s : other) list += (list.empty() ? "" : ", ") + s;
                item(ReportItem::LeftOut, op, list + " on a UI object, not brought over");
            }
            walk(k, op);
        }
    };
    walk(idx, path);
    // Unity packs a canvas's default font only when one of its texts uses it.
    if (usesDefault && !refOf(b["defaultFont"]).null()) cv.defaultFont = fontOf(b["defaultFont"], path);
    m_out->canvases.push_back(std::move(cv));
}

// The scene's PSXTilemapRenderer: its PSXTilemap asset becomes Scene.tilemap.
void Importer::tilemapOf(const YNode& rb, const std::string& path) {
    if (m_tilemapSeen) {
        item(ReportItem::LeftOut, path,
             "a second PSXTilemapRenderer: a scene has one tilemap (Unity refuses to export this scene)");
        return;
    }
    m_tilemapSeen = true;
    const Ref r = refOf(rb["tilemap"]);
    if (r.null()) return;
    const std::string asset = m_index.path(r.guid);
    const YNode* b = assetBody(r, "PSXTilemap");
    if (!b) {
        item(ReportItem::Missing, path, "tilemap (guid " + r.guid + ") is not in the project");
        return;
    }
    Tilemap t;
    if (refOf((*b)["tileset"]).null())
        item(ReportItem::LeftOut, path, "tilemap " + asset + " has no tileset (Unity refuses to export it)");
    t.tileset = sheetOf((*b)["tileset"], path);
    const int w = std::max(1, int((*b)["width"].integer(32))), h = std::max(1, int((*b)["height"].integer(32)));
    t.width = std::min(w, Tilemap::kMaxSide);
    t.height = std::min(h, Tilemap::kMaxSide);
    if (t.width != w || t.height != h)
        item(ReportItem::Changed, path,
             "tilemap " + asset + " is " + std::to_string(w) + "x" + std::to_string(h) + "; cut to " +
                 std::to_string(t.width) + "x" + std::to_string(t.height) + " (Unity refuses more than 256 a side)");
    for (const YNode& bn : (*b)["brushes"].seq) {
        TileBrush br;
        if (const YNode* n = bn.find("name")) br.name = n->str();
        br.cell = int(bn["tilesetCell"].integer(0));
        br.walkable = bn["walkable"].flag(true);
        br.kind = int(bn["objectKind"].integer(0));
        br.id = int(bn["objectId"].integer(-1));
        const auto c = colorOf(bn["editorColor"], {1, 1, 1, 1});
        br.color = {c[0], c[1], c[2]};
        t.brushes.push_back(br);
    }
    if (const YNode* k = b->find("objectKindNames"); k && k->kind == YNode::Seq) {
        t.kindNames.clear();
        for (const YNode& n : k->seq) t.kindNames.push_back(n.str());
    }
    // cells: little-endian int32s as hex, row by row; PSXTilemap.EnsureCells
    // fills a short list with -1 and cuts a long one.
    const std::string& hex = (*b)["cells"].str();
    const std::vector<int32_t> cells = hexInts(hex);
    const size_t need = size_t(w) * size_t(h);
    if (hex.size() != need * 8)
        item(ReportItem::Changed, path,
             "tilemap " + asset + " stores " + std::to_string(hex.size() / 8) + " cells for its " + std::to_string(w) +
                 "x" + std::to_string(h) + " map; the missing ones are empty and extra ones dropped, as Unity does");
    t.cells.assign(size_t(t.width) * size_t(t.height), -1);
    for (int y = 0; y < t.height; ++y)
        for (int x = 0; x < t.width; ++x) {
            const size_t i = size_t(y) * size_t(w) + size_t(x);
            if (i < cells.size()) t.cells[size_t(y * t.width + x)] = cells[i];
        }
    m_out->tilemap = std::move(t);
}

// LoadingScreenPrefab: the first PSXCanvas in the prefab (the root first,
// then depth-first, inactive ones too: GetComponentInChildren(true)) becomes
// a canvas of the scene, named so it does not clash, and the scene's loading canvas.
void Importer::loadingScreen(const Ref& prefab) {
    const std::string p = m_index.path(prefab.guid);
    const fs::path file = m_index.file(prefab.guid);
    if (file.empty() || extOf(p) != ".prefab") {
        item(ReportItem::Missing, "",
             "loading screen " + (p.empty() ? "(guid " + prefab.guid + ")" : p) + " is not a prefab in the project");
        return;
    }
    std::vector<YDoc>& docs = keep(parsedFile(file));
    const Unit u = buildUnit(docs, 1);
    int found = -1;
    std::function<void(int)> find = [&](int i) {
        if (found >= 0) return;
        for (const UComp& c : m_objs[size_t(i)].comps)
            if (c.classId == 114 && c.cls == "PSXCanvas") {
                found = i;
                return;
            }
        for (int k : m_objs[size_t(i)].children) find(k);
    };
    for (int r : u.roots) find(r);
    if (found < 0) {
        item(ReportItem::LeftOut, "", "loading screen " + p + " holds no PSXCanvas, so Unity shows none either");
        return;
    }
    const size_t before = m_out->canvases.size();
    convertCanvas(found, fs::path(p).stem().string() + " (loading screen)/" + m_objs[size_t(found)].name, nullptr);
    if (m_out->canvases.size() == before) return;
    UICanvas& cv = m_out->canvases.back();
    const std::string want = cv.name;
    auto taken = [&](const std::string& n) {
        for (size_t i = 0; i + 1 < m_out->canvases.size(); ++i)
            if (m_out->canvases[i].name == n) return true;
        return false;
    };
    if (taken(want)) {
        cv.name = uniqueName(want + "_loading", taken);
        item(ReportItem::Changed, "",
             "loading screen " + p + ": its canvas " + want + " is named " + cv.name +
                 " here, the scene has a canvas " + want);
    }
    m_out->settings.loadingCanvas = cv.name;
}

}  // namespace detail

}  // namespace splash::unity
