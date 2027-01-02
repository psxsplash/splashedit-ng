#include "gpu_raster.hh"
#include "scene/internal.hh"

namespace splash::sceneimpl {

namespace {

const std::initializer_list<std::pair<const char*, UIElementType>> kUITypes = {
    {"image", UIElementType::Image},       {"box", UIElementType::Box},   {"text", UIElementType::Text},
    {"progress", UIElementType::Progress}, {"line", UIElementType::Line}, {"triangle", UIElementType::Triangle}};
const std::initializer_list<std::pair<const char*, UITextAlign>> kTextAligns = {
    {"left", UITextAlign::Left}, {"center", UITextAlign::Centre}, {"right", UITextAlign::Right}};

json rgb(const std::array<float, 3>& c) { return json::array({c[0], c[1], c[2]}); }

void readRgb(const json& j, const char* key, std::array<float, 3>& c) {
    if (j.contains(key))
        for (int i = 0; i < 3; i++) c[size_t(i)] = f(j[key].at(size_t(i)));
}

template <size_t N>
void readInts(const json& j, const char* key, std::array<int, N>& v) {
    if (j.contains(key))
        for (size_t i = 0; i < N; i++) v[i] = j[key].at(i).get<int>();
}

}  // namespace

json writeFont(const UIFont& fo) {
    json j = {{"name", fo.name}};
    if (!fo.bitmap.empty()) {
        j["bitmap"] = fo.bitmap;
        j["glyphWidth"] = fo.glyphWidth;
        j["glyphHeight"] = fo.glyphHeight;
        if (fo.monospace) j["monospace"] = true;
        if (fo.gap != 1) j["gap"] = fo.gap;
        if (!fo.advances.empty()) j["advances"] = fo.advances;
    } else {
        j["source"] = fo.source;
        j["size"] = fo.size;
    }
    if (fo.greyLevels) j["greyLevels"] = true;
    if (fo.shared) j["shared"] = true;
    putExtras(j, fo.extra);
    return j;
}

UIFont readFont(const json& j) {
    UIFont fo;
    fo.name = j.value("name", "");
    fo.source = j.value("source", "");
    fo.size = j.value("size", fo.size);
    fo.bitmap = j.value("bitmap", "");
    fo.glyphWidth = j.value("glyphWidth", fo.glyphWidth);
    fo.glyphHeight = j.value("glyphHeight", fo.glyphHeight);
    fo.monospace = j.value("monospace", fo.monospace);
    fo.gap = j.value("gap", fo.gap);
    if (j.contains("advances")) fo.advances = j["advances"].get<std::vector<int>>();
    fo.greyLevels = j.value("greyLevels", false);
    fo.shared = j.value("shared", false);
    if (fo.source.empty() == fo.bitmap.empty()) fail("font '" + fo.name + "': set exactly one of source and bitmap");
    if (!fo.source.empty() && (fo.size < 4 || fo.size > 64)) fail("font '" + fo.name + "': size must be 4..64");
    if (!fo.bitmap.empty() && (fo.glyphWidth < 1 || fo.glyphWidth > 64 || fo.glyphHeight < 1 || fo.glyphHeight > 64))
        fail("font '" + fo.name + "': glyphWidth and glyphHeight must be 1..64");
    if (fo.gap < 0 || fo.gap > 16) fail("font '" + fo.name + "': gap must be 0..16");
    if (!fo.advances.empty() && fo.advances.size() != 96) fail("font '" + fo.name + "': advances needs 96 entries");
    fo.extra = extrasOf(j, writeFont(fo));
    return fo;
}

namespace {

json writeSpriteAnim(const SpriteAnim& a) {
    json j = {{"name", a.name},
              {"firstFrame", a.firstFrame},
              {"frameCount", a.frameCount},
              {"frameDuration", a.frameDuration},
              {"loop", a.loop}};
    putExtras(j, a.extra);
    return j;
}

SpriteAnim readSpriteAnim(const json& j) {
    SpriteAnim a;
    a.name = j.value("name", a.name);
    a.firstFrame = j.value("firstFrame", a.firstFrame);
    a.frameCount = j.value("frameCount", a.frameCount);
    a.frameDuration = j.value("frameDuration", a.frameDuration);
    a.loop = j.value("loop", a.loop);
    a.extra = extrasOf(j, writeSpriteAnim(a));
    return a;
}

}  // namespace

// Sheets read as written: out-of-range cells and frames load and are
// reported by the export, so the editor can show and fix them.
json writeSpriteSheet(const SpriteSheet& s) {
    json anims = json::array();
    for (const SpriteAnim& a : s.anims) anims.push_back(writeSpriteAnim(a));
    json j = {{"name", s.name},       {"texture", s.texture},  {"bitDepth", int(s.bitDepth)},
              {"cellWidth", s.cellW}, {"cellHeight", s.cellH}, {"anims", anims}};
    if (s.semiTransparent) j["semiTransparent"] = true;
    putExtras(j, s.extra);
    return j;
}

SpriteSheet readSpriteSheet(const json& j) {
    SpriteSheet s;
    s.name = j.value("name", "");
    s.texture = j.value("texture", "");
    int bd = j.value("bitDepth", int(s.bitDepth));
    if (bd != 4 && bd != 8 && bd != 16) fail("sprite sheet '" + s.name + "': bitDepth must be 4, 8 or 16");
    s.bitDepth = BitDepth(bd);
    s.cellW = j.value("cellWidth", s.cellW);
    s.cellH = j.value("cellHeight", s.cellH);
    s.semiTransparent = j.value("semiTransparent", false);
    for (const json& aj : j.value("anims", json::array())) s.anims.push_back(readSpriteAnim(aj));
    s.extra = extrasOf(j, writeSpriteSheet(s));
    return s;
}

namespace {

json writeTileBrush(const TileBrush& b) {
    json j = {{"name", b.name}, {"cell", b.cell}, {"walkable", b.walkable},
              {"kind", b.kind}, {"id", b.id},     {"color", rgb(b.color)}};
    putExtras(j, b.extra);
    return j;
}

TileBrush readTileBrush(const json& j) {
    TileBrush b;
    b.name = j.value("name", b.name);
    b.cell = j.value("cell", b.cell);
    b.walkable = j.value("walkable", b.walkable);
    b.kind = j.value("kind", b.kind);
    b.id = j.value("id", b.id);
    readRgb(j, "color", b.color);
    b.extra = extrasOf(j, writeTileBrush(b));
    return b;
}

}  // namespace

// The cells as one string a row, top row first: the brush indices separated
// by spaces and right-aligned to the widest, so a map reads (and diffs) as a
// grid, " 0  0  1 -1". Read back split on any whitespace; the earlier array of
// number arrays still reads. Brush indices read as written (one past the
// brushes is reported by the export); the grid is made width x height, cells
// past the end of a row or the rows read empty.
json writeTilemap(const Tilemap& t) {
    json brushes = json::array(), kinds = json::array(), rows = json::array();
    for (const TileBrush& b : t.brushes) brushes.push_back(writeTileBrush(b));
    for (const std::string& k : t.kindNames) kinds.push_back(k);
    size_t w = 1;
    for (int c : t.cells) w = std::max(w, std::to_string(c).size());
    for (int y = 0; y < t.height; y++) {
        std::string row;
        for (int x = 0; x < t.width; x++) {
            const std::string v = std::to_string(t.at(x, y));
            row += (x ? " " : "") + std::string(w - v.size(), ' ') + v;
        }
        rows.push_back(row);
    }
    json j = {{"tileset", t.tileset}, {"width", t.width},   {"height", t.height},
              {"brushes", brushes},   {"kindNames", kinds}, {"cells", rows}};
    putExtras(j, t.extra);
    return j;
}

Tilemap readTilemap(const json& j) {
    Tilemap t;
    t.tileset = j.value("tileset", "");
    t.width = std::clamp(j.value("width", t.width), 1, Tilemap::kMaxSide);
    t.height = std::clamp(j.value("height", t.height), 1, Tilemap::kMaxSide);
    for (const json& bj : j.value("brushes", json::array())) t.brushes.push_back(readTileBrush(bj));
    if (j.contains("kindNames")) t.kindNames = j["kindNames"].get<std::vector<std::string>>();
    t.cells.assign(size_t(t.width * t.height), -1);
    const json rows = j.value("cells", json::array());
    for (int y = 0; y < t.height && y < int(rows.size()); y++) {
        const json& row = rows[size_t(y)];
        std::vector<int> v;
        if (row.is_string()) {
            std::istringstream in(row.get<std::string>());
            for (std::string tok; in >> tok;) {
                int n = 0;
                const auto [end, ec] = std::from_chars(tok.data(), tok.data() + tok.size(), n);
                if (ec != std::errc() || end != tok.data() + tok.size())
                    fail("tilemap row " + std::to_string(y + 1) + ": '" + tok + "' is not a brush index");
                v.push_back(n);
            }
        } else {
            for (const json& c : row) v.push_back(c.get<int>());
        }
        for (int x = 0; x < t.width && x < int(v.size()); x++) t.cells[size_t(y * t.width + x)] = v[size_t(x)];
    }
    t.extra = extrasOf(j, writeTilemap(t));
    return t;
}

namespace {

json pairs(const std::array<std::array<float, 2>, 3>& v) {
    json j = json::array();
    for (const auto& p : v) j.push_back(json::array({p[0], p[1]}));
    return j;
}

// Three pairs of fractions 0..1; `where` names the element.
std::array<std::array<float, 2>, 3> readPairs(const json& j, const char* key, const std::string& where) {
    std::array<std::array<float, 2>, 3> v{};
    for (size_t i = 0; i < 3; i++)
        for (size_t k = 0; k < 2; k++) {
            v[i][k] = f(j[key].at(i).at(k));
            if (!(v[i][k] >= 0 && v[i][k] <= 1)) fail(where + ": " + key + " must be 0..1");
        }
    return v;
}

// The fields of a texture: a sheet's cell stands in for the element's own.
void writeTexture(json& j, const UIElement& e) {
    j["texture"] = e.texture.empty() ? json(nullptr) : json(e.texture);
    j["bitDepth"] = int(e.bitDepth);
    j["cutout"] = e.cutout;
    if (!e.sheet.empty()) {
        j["sheet"] = e.sheet;
        j["cell"] = e.cell;
        if (e.type == UIElementType::Image && !e.anim.empty()) {
            j["anim"] = e.anim;
            if (!e.animAtStart) j["animAtStart"] = false;
        }
    }
}

json writeElement(const UIElement& e) {
    if (!e.unknown.empty()) return json::parse(e.unknown);
    json j = {{"type", enumTo(e.type, kUITypes)}, {"name", e.name}, {"visible", e.visible}};
    if (e.type == UIElementType::Line) {
        j["from"] = json::array({e.from[0], e.from[1]});
        j["to"] = json::array({e.to[0], e.to[1]});
    } else {
        j["rect"] = json::array({e.rect[0], e.rect[1], e.rect[2], e.rect[3]});
        j["anchorMin"] = json::array({e.anchorMin[0], e.anchorMin[1]});
        j["anchorMax"] = json::array({e.anchorMax[0], e.anchorMax[1]});
    }
    j["color"] = rgb(e.color);
    // Written only when not opaque, so scenes without blending keep their bytes.
    if (e.blend != UIBlend::Opaque) j["blend"] = enumTo(e.blend, kBlends);
    switch (e.type) {
        case UIElementType::Text:
            j["text"] = e.text;
            j["font"] = e.font.empty() ? json(nullptr) : json(e.font);
            // Written only when not left, so older scenes keep their bytes.
            if (e.align != UITextAlign::Left) j["align"] = enumTo(e.align, kTextAligns);
            if (!e.textKey.empty()) j["textKey"] = e.textKey;
            break;
        case UIElementType::Progress:
            j["background"] = rgb(e.background);
            j["value"] = e.value;
            break;
        case UIElementType::Image:
            writeTexture(j, e);
            break;
        case UIElementType::Triangle: {
            j["points"] = pairs(e.points);
            const auto neutral = [](float c) { return uiColorByte(c) == 128; };
            bool plain = true;
            for (const auto& c : e.vertexColors) plain &= std::all_of(c.begin(), c.end(), neutral);
            if (!plain)
                j["vertexColors"] =
                    json::array({rgb(e.vertexColors[0]), rgb(e.vertexColors[1]), rgb(e.vertexColors[2])});
            if (e.uv && *e.uv != e.points) j["uv"] = pairs(*e.uv);
            writeTexture(j, e);
            break;
        }
        default:
            break;
    }
    putExtras(j, e.extra);
    return j;
}

UIElement readElement(const json& j, const std::string& canvas) {
    UIElement e;
    std::string type = j.at("type").get<std::string>();
    if (std::none_of(kUITypes.begin(), kUITypes.end(), [&](const auto& t) { return type == t.first; })) {
        e.name = j.value("name", "");
        e.unknown = j.dump();
        return e;
    }
    e.type = enumFrom(j.at("type"), kUITypes);
    e.name = j.value("name", "");
    e.visible = j.value("visible", true);
    readInts(j, "rect", e.rect);
    if (j.contains("anchorMin"))
        for (size_t i = 0; i < 2; i++) e.anchorMin[i] = f(j["anchorMin"].at(i));
    if (j.contains("anchorMax"))
        for (size_t i = 0; i < 2; i++) e.anchorMax[i] = f(j["anchorMax"].at(i));
    for (size_t i = 0; i < 2; i++)
        if (e.anchorMin[i] < 0 || e.anchorMax[i] > 1 || e.anchorMin[i] > e.anchorMax[i])
            fail("canvas '" + canvas + "', element '" + e.name + "': anchors must satisfy 0 <= min <= max <= 1");
    readRgb(j, "color", e.color);
    if (j.contains("blend")) e.blend = enumFrom(j["blend"], kBlends);
    e.text = j.value("text", "");
    if (j.contains("font") && !j["font"].is_null()) e.font = j["font"].get<std::string>();
    if (e.type == UIElementType::Text && j.contains("align")) e.align = enumFrom(j["align"], kTextAligns);
    if (j.contains("textKey") && j["textKey"].is_string()) e.textKey = j["textKey"].get<std::string>();
    readInts(j, "from", e.from);
    readInts(j, "to", e.to);
    readRgb(j, "background", e.background);
    e.value = j.value("value", 0);
    if (e.value < 0 || e.value > 100) fail("canvas '" + canvas + "', element '" + e.name + "': value must be 0..100");
    if (j.contains("texture") && !j["texture"].is_null()) e.texture = j["texture"].get<std::string>();
    int bd = j.value("bitDepth", int(e.bitDepth));
    if (bd != 4 && bd != 8 && bd != 16)
        fail("canvas '" + canvas + "', element '" + e.name + "': bitDepth must be 4, 8 or 16");
    e.bitDepth = BitDepth(bd);
    e.cutout = j.value("cutout", e.cutout);
    if (takesTexture(e) && j.contains("sheet") && !j["sheet"].is_null()) {
        e.sheet = j["sheet"].get<std::string>();
        e.cell = j.value("cell", 0);
        if (e.cell < 0 || e.cell > 255) fail("canvas '" + canvas + "', element '" + e.name + "': cell must be 0..255");
        if (e.type == UIElementType::Image && j.contains("anim") && !j["anim"].is_null()) {
            e.anim = j["anim"].get<std::string>();
            e.animAtStart = j.value("animAtStart", true);
        }
    }
    if (e.type == UIElementType::Triangle) {
        const std::string where = "canvas '" + canvas + "', element '" + e.name + "'";
        if (j.contains("points")) e.points = readPairs(j, "points", where);
        if (j.contains("vertexColors"))
            for (size_t i = 0; i < 3; i++)
                for (size_t k = 0; k < 3; k++) e.vertexColors[i][k] = f(j["vertexColors"].at(i).at(k));
        if (j.contains("uv") && !j["uv"].is_null()) e.uv = readPairs(j, "uv", where);
    }
    json written = writeElement(e);
    // These are the element's own even when they say what is not written back
    // ("opaque", neutral colours, uv equal to the points).
    written["blend"] = nullptr;
    if (e.type == UIElementType::Image && !e.sheet.empty()) written["anim"] = nullptr, written["animAtStart"] = nullptr;
    if (e.type == UIElementType::Triangle) written["vertexColors"] = nullptr, written["uv"] = nullptr;
    e.extra = extrasOf(j, written);
    return e;
}

}  // namespace

json writeCanvas(const UICanvas& c) {
    json els = json::array();
    for (const UIElement& e : c.elements) els.push_back(writeElement(e));
    json j = {{"name", c.name},
              {"visible", c.visible},
              {"sortOrder", c.sortOrder},
              {"defaultFont", c.defaultFont.empty() ? json(nullptr) : json(c.defaultFont)},
              {"elements", els}};
    putExtras(j, c.extra);
    return j;
}

UICanvas readCanvas(const json& j) {
    UICanvas c;
    c.name = j.value("name", "");
    c.visible = j.value("visible", true);
    c.sortOrder = j.value("sortOrder", 0);
    if (c.sortOrder < 0 || c.sortOrder > 255) fail("canvas '" + c.name + "': sortOrder must be 0..255");
    if (j.contains("defaultFont") && !j["defaultFont"].is_null()) c.defaultFont = j["defaultFont"].get<std::string>();
    for (const json& ej : j.value("elements", json::array())) c.elements.push_back(readElement(ej, c.name));
    c.extra = extrasOf(j, writeCanvas(c));
    return c;
}

}  // namespace splash::sceneimpl

namespace splash {

using namespace sceneimpl;

namespace {
constexpr const char* kUIElementsMarker = "splashedit-ui-elements";
constexpr int kUIElementsVersion = 1;
}  // namespace

const std::string& effectiveFont(const UICanvas& canvas, const UIElement& e) {
    return e.font.empty() ? canvas.defaultFont : e.font;
}

bool takesTexture(const UIElement& e) { return e.type == UIElementType::Image || e.type == UIElementType::Triangle; }

int uiFraction12(float f) { return clampv(roundToInt(f * 4096.f), 0, 4096); }

uint8_t uiColorByte(float c) { return uint8_t(clampv(roundToInt(c * 255.f), 0, 255)); }

std::array<std::array<int, 2>, 3> uiTrianglePoints(const UIElement& e, int x, int y, int w, int h) {
    std::array<std::array<int, 2>, 3> out{};
    for (size_t i = 0; i < 3; i++)
        out[i] = {x + ((uiFraction12(e.points[i][0]) * w + 2048) >> 12),
                  y + ((uiFraction12(e.points[i][1]) * h + 2048) >> 12)};
    return out;
}

UiTexels uiTriangleTexels(const UIElement& e, int texW, int texH) {
    const auto& from = e.uv ? *e.uv : e.points;
    const int size[2] = {texW, texH};
    UiTexels out;
    for (size_t i = 0; i < 3; i++)
        for (size_t a = 0; a < 2; a++) {
            const int texel = clampv(roundToInt(from[i][a] * float(size[a])), 0, size[a]);
            out.end[i][a] = texel == size[a];
            out.at[i][a] = std::min(texel, size[a] - 1);
        }
    return out;
}

std::array<std::array<int, 2>, 3> uiTriangleDrawnTexels(const UIElement& e, int w, int h, int texW, int texH) {
    const UiTexels t = uiTriangleTexels(e, texW, texH);
    const auto p = uiTrianglePoints(e, 0, 0, w, h);
    gpuraster::Point q[3];
    for (size_t i = 0; i < 3; i++)
        q[i] = {p[i][0], p[i][1], 0, 0, 0, t.at[i][0] + t.end[i][0], t.at[i][1] + t.end[i][1]};
    bool past[2] = {texW < 256, texH < 256};
    gpuraster::triangle(q[0], q[1], q[2], false, true, w + 1, h + 1, [&](int, int, int, int, int, int u, int v) {
        past[0] &= u < texW;
        past[1] &= v < texH;
    });
    auto out = t.at;
    for (size_t i = 0; i < 3; i++)
        for (size_t a = 0; a < 2; a++) out[i][a] += t.end[i][a] && past[a];
    return out;
}

bool blendable(const UICanvas& canvas, const UIElement& e) {
    return e.type != UIElementType::Text || !effectiveFont(canvas, e).empty();
}

std::string writeUIElementsText(const std::vector<UIElement>& elements) {
    json j;
    j[kUIElementsMarker] = kUIElementsVersion;
    json els = json::array();
    for (const UIElement& e : elements) els.push_back(writeElement(e));
    j["elements"] = els;
    return j.dump(2);
}

std::optional<std::vector<UIElement>> readUIElementsText(const std::string& text) {
    json j = json::parse(text, nullptr, false);
    if (j.is_discarded() || !j.is_object()) return std::nullopt;
    auto marker = j.find(kUIElementsMarker);
    if (marker == j.end() || !marker->is_number_integer() || marker->get<std::int64_t>() != kUIElementsVersion)
        return std::nullopt;
    auto els = j.find("elements");
    if (els == j.end() || !els->is_array() || els->empty()) return std::nullopt;
    std::vector<UIElement> out;
    try {
        for (const json& ej : *els) {
            if (!ej.is_object()) return std::nullopt;
            out.push_back(readElement(ej, "clipboard"));
        }
    } catch (const std::exception&) {
        return std::nullopt;
    }
    return out;
}

}  // namespace splash
