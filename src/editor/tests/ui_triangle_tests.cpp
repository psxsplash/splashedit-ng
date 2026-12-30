#include "test_helpers.hh"

using namespace edtest;

// The Triangle canvas element: scene JSON, clipboard, export bytes, handles,
// problems and the preview.

using splash::UIBlend;
using splash::UIElement;
using splash::UIElementType;

namespace {

UIElement triangle(const char* name, int x, int y, int w, int h) {
    UIElement e = uiBox(name, x, y, w, h);
    e.type = UIElementType::Triangle;
    return e;
}

splash::Scene sceneOf(std::vector<UIElement> els) {
    splash::Scene sc;
    splash::UICanvas cv;
    cv.name = "hud";
    cv.elements = std::move(els);
    sc.canvases.push_back(cv);
    return sc;
}

// A size x size image of 16 colours: red rises along x, green downwards.
void saveGradient(const std::filesystem::path& file, int size) {
    splash::Image img;
    img.width = img.height = size;
    for (int row = 0; row < size; row++)  // bottom row first
        for (int x = 0; x < size; x++)
            img.pixels.push_back({float(x * 4 / size) / 3, float((size - 1 - row) * 4 / size) / 3, 1, 1});
    splash::savePng(img, file);
}

}  // namespace

TEST(UiCanvas, testUiTriangleSaveLoad) {
    namespace fs = std::filesystem;
    const fs::path dir = g_outDir / "uitriangle";
    fs::remove_all(dir);
    fs::create_directories(dir);
    UIElement plain = triangle("plain", 10, 20, 64, 48);
    UIElement full = triangle("full", 100, 20, 64, 48);
    full.points = {{{0.25f, 0.5f}, {1, 0}, {0.75f, 1}}};
    full.vertexColors = {{{1, 0, 0}, {0, 1, 0}, {0, 0, 1}}};
    full.uv = {{{0, 0}, {1, 0}, {0, 1}}};
    full.texture = "a.png";
    full.bitDepth = splash::BitDepth::Bpp4;
    full.blend = UIBlend::Half;
    UIElement cell = triangle("cell", 0, 0, 16, 16);
    cell.sheet = "hero";
    cell.cell = 3;
    // Neutral colours and a uv equal to the points are not written.
    UIElement same = triangle("same", 0, 0, 16, 16);
    same.uv = same.points;
    for (auto& c : same.vertexColors) c = {128 / 255.f, 128 / 255.f, 128 / 255.f};
    const splash::Scene sc = sceneOf({plain, full, cell, same});
    splash::saveScene(sc, dir / "t.scene");
    const std::string text = fileBytes(dir / "t.scene");
    auto count = [&](const std::string& what) {
        int n = 0;
        for (size_t at = text.find(what); at != std::string::npos; at = text.find(what, at + 1)) n++;
        return n;
    };
    CHECK(count("\"triangle\"") == 4 && count("\"points\"") == 4);
    CHECK(count("\"vertexColors\"") == 1 && count("\"uv\"") == 1 && count("\"cell\"") >= 1);
    const splash::Scene back = splash::loadScene(dir / "t.scene");
    const auto& els = back.canvases[0].elements;
    CHECK(els.size() == 4);
    if (els.size() != 4) return;
    CHECK(els[0].type == UIElementType::Triangle && els[0].points == plain.points && !els[0].uv &&
          els[0].vertexColors == plain.vertexColors);
    CHECK(els[1].points == full.points && els[1].vertexColors == full.vertexColors && els[1].uv == full.uv &&
          els[1].texture == "a.png" && els[1].bitDepth == splash::BitDepth::Bpp4 && els[1].blend == UIBlend::Half);
    CHECK(els[2].sheet == "hero" && els[2].cell == 3);
    for (const UIElement& e : els) CHECK(e.unknown.empty() && e.extra.empty());
    // A second save is the same file.
    splash::saveScene(back, dir / "t2.scene");
    CHECK(fileBytes(dir / "t2.scene") == text);
    // Written by hand: neutral colours and a null uv are the element's own keys.
    const auto hand = splash::readUIElementsText(
        R"({"splashedit-ui-elements": 1, "elements": [{"type": "triangle", "name": "h", "rect": [0, 0, 8, 8],
            "vertexColors": [[0.5, 0.5, 0.5], [0.5, 0.5, 0.5], [0.5, 0.5, 0.5]], "uv": null}]})");
    CHECK(hand && hand->size() == 1 && hand->at(0).extra.empty() && hand->at(0).points == plain.points);
    CHECK(!splash::readUIElementsText(
        R"({"splashedit-ui-elements": 1, "elements": [{"type": "triangle", "name": "h", "points": [[0, 0], [1.5, 0], [0, 1]]}]})"));
    // The clipboard carries every field.
    const auto copy = splash::readUIElementsText(splash::writeUIElementsText({full}));
    CHECK(copy && copy->size() == 1 && copy->at(0).points == full.points &&
          copy->at(0).vertexColors == full.vertexColors && copy->at(0).uv == full.uv);
}

TEST(UiCanvas, testUiTriangleMath) {
    // Every pixel of a rect survives being stored as a fraction.
    editor::uic::Screen s;
    for (int w : {1, 7, 33, 64, 100, 319})
        for (int p = 0; p <= w; p++) {
            UIElement e = triangle("t", 5, 9, w, 40);
            const std::array<int, 2> at = editor::uic::setTrianglePoint(e, 1, 5 + p, 9 + 17, s);
            CHECK(at[0] == 5 + p && at[1] == 26);
            const auto q = splash::uiTrianglePoints(e, 5, 9, w, 40);
            CHECK(q[1][0] == 5 + p && q[1][1] == 26);
        }
    UIElement e = triangle("t", 0, 0, 32, 32);
    // A UI Position track starts where it is, off the screen too; a box starts at 0.
    CHECK((splash::uiPositionTrackStart(triangle("t", -20, 7, 32, 32)) == std::array<int, 2>{-20, 7}));
    CHECK((splash::uiPositionTrackStart(uiBox("b", -20, 7, 32, 32)) == std::array<int, 2>{0, 7}));
    // Outside the rect it stops at the edge.
    CHECK((editor::uic::setTrianglePoint(e, 0, 90, -4, s) == std::array<int, 2>{32, 0}));
    CHECK(splash::uiVertexColor(200, 128) == 200 && splash::uiVertexColor(200, 255) == 255 &&
          splash::uiVertexColor(200, 64) == 100);
    // The pack holds the last texel at the far edge, and which they are.
    using Texels = std::array<std::array<int, 2>, 3>;
    e = triangle("t", 0, 0, 32, 32);
    const splash::UiTexels packed = splash::uiTriangleTexels(e, 32, 32);
    CHECK((packed.at == Texels{{{16, 0}, {31, 31}, {0, 31}}}));
    CHECK((packed.end == std::array<std::array<bool, 2>, 3>{{{false, false}, {true, true}, {false, true}}}));
    // Drawn, one past it below 2x and the last itself from 2x up.
    CHECK((splash::uiTriangleDrawnTexels(e, 32, 32, 32, 32) == Texels{{{16, 0}, {32, 32}, {0, 32}}}));
    CHECK((splash::uiTriangleDrawnTexels(e, 63, 64, 32, 32) == Texels{{{16, 0}, {32, 31}, {0, 31}}}));
    // Setting one texel leaves the other two.
    e.uv = e.points;
    (*e.uv)[0] = {0.25f, 0};
    CHECK((splash::uiTriangleDrawnTexels(e, 32, 32, 32, 32) == Texels{{{8, 0}, {32, 32}, {0, 32}}}));
    // Mirrored, the first column would show texel 32.
    e.points = {{{0, 0}, {1, 0}, {0, 1}}};
    e.uv = {{{1, 0}, {0, 0}, {1, 1}}};
    CHECK((splash::uiTriangleDrawnTexels(e, 32, 32, 32, 32) == Texels{{{31, 0}, {0, 0}, {31, 32}}}));
    // Below 2x, but skewed by rounding: 61 pixels would show row 32.
    e = triangle("t", 0, 0, 63, 63);
    e.points = {{{1, 1}, {0, 1}, {1, 1 / 63.f}}};
    CHECK((splash::uiTriangleDrawnTexels(e, 63, 63, 32, 32)[0][1] == 31));
}

TEST(UiCanvas, testUiTriangleExport) {
    using namespace roomtest;
    namespace fs = std::filesystem;
    const fs::path project = g_outDir / "uitriangle-export";
    fs::remove_all(project);
    fs::create_directories(project);
    fs::copy(fs::path(SPLASHEDIT_SOURCE_DIR) / "examples" / "courtyard", project, fs::copy_options::recursive);
    saveGradient(project / "grad.png", 32);
    splash::Scene sc = splash::loadScene(project / "courtyard.scene");
    sc.canvases.clear();
    sc.fonts.clear();
    UIElement flat = triangle("flat", -8, 12, 64, 48);
    flat.color = {1, 0.5f, 0};
    UIElement shaded = triangle("shaded", 0, 0, 40, 40);
    shaded.vertexColors[2] = {1, 0, 0.25f};
    shaded.blend = UIBlend::Add;
    UIElement tex = triangle("tex", 100, 100, 32, 32);
    tex.texture = "grad.png";
    tex.bitDepth = splash::BitDepth::Bpp4;
    tex.blend = UIBlend::Half;
    UIElement image = uiBox("image", 200, 100, 32, 32);
    image.type = UIElementType::Image;
    image.texture = "grad.png";
    image.bitDepth = splash::BitDepth::Bpp4;
    image.blend = UIBlend::Half;
    sc.canvases = sceneOf({flat, uiBox("box", 0, 0, 8, 8), shaded, tex, image}).canvases;
    const splash::ExportResult r = splash::exportSplashpack(sc, project, project / "t.splashpack");
    CHECK(r.ok());
    for (const std::string& e : r.errors) std::fprintf(stderr, "  export error: %s\n", e.c_str());
    const std::string b = readAll(project / "t.splashpack");
    if (!r.ok() || b.size() < 200) return;
    // No new pack version for the type.
    splash::Scene noTri = sc;
    noTri.canvases[0].elements = {uiBox("box", 0, 0, 8, 8)};
    CHECK(splash::exportSplashpack(noTri, project, project / "n.splashpack").ok());
    CHECK(rd16(b, 2) == rd16(readAll(project / "n.splashpack"), 2));

    auto elements = [&](const std::string& p, size_t table) { return size_t(rd32(p, table)); };
    const size_t els = elements(b, size_t(rd32(b, 96)));
    CHECK(els % 4 == 0 && els + 5 * 48 <= b.size());
    auto record = [&](const std::string& p, size_t base, int i) {
        const size_t e = base + size_t(i) * 48, at = size_t(rd32(p, e + 24));
        CHECK(uint8_t(p[e]) == 5 && at % 4 == 0 && at >= base + 48 && at + 36 <= p.size());
        for (size_t k = 28; k < 48; k++) CHECK(p[e + k] == 0);
        return at;
    };
    auto points = [&](size_t at) {
        std::array<int, 6> v{};
        for (size_t k = 0; k < 6; k++) v[k] = rdi16(b, at + k * 2);
        return v;
    };
    auto bytes = [](const std::string& p, size_t at, size_t n) {
        std::vector<int> v;
        for (size_t k = 0; k < n; k++) v.push_back(uint8_t(p[at + k]));
        return v;
    };
    using V = std::vector<int>;
    // Rect and colour in the element record, as every type has them.
    CHECK(rdi16(b, els + 8) == -8 && rdi16(b, els + 10) == 12 && rdi16(b, els + 12) == 64 && rdi16(b, els + 14) == 48);
    CHECK((bytes(b, els + 20, 3) == V{255, 128, 0}) && uint8_t(b[els + 1]) == 0x01);
    const size_t f0 = record(b, els, 0);
    CHECK((points(f0) == std::array<int, 6>{2048, 0, 4096, 4096, 0, 4096}));
    CHECK((bytes(b, f0 + 12, 9) == V(9, 128)) && (bytes(b, f0 + 21, 15) == V(15, 0)));
    const size_t f2 = record(b, els, 2);
    CHECK((bytes(b, f2 + 12, 9) == V{128, 128, 128, 128, 128, 128, 255, 0, 64}) && uint8_t(b[f2 + 21]) == 0);
    CHECK(uint8_t(b[els + 2 * 48 + 1]) == 0x05);
    // Textured: the page, CLUT and depth of the Image of the same file (packed
    // once for both), and its corners, the last texel at the far edge.
    const size_t f3 = record(b, els, 3), im = els + 4 * 48 + 24;
    CHECK(uint8_t(b[f3 + 21]) == (1 | 0x08 | 0x10 | 0x40));  // textured; u and v of B, v of C at the far edge
    CHECK(bytes(b, f3 + 22, 7) == [&] {
        V v = bytes(b, im, 6);
        v.push_back(uint8_t(b[im + 10]));
        return v;
    }());
    const V box = bytes(b, im + 6, 4);  // u0, v0, u1, v1
    CHECK((bytes(b, f3 + 29, 7) == V{box[0] + 16, box[1], box[2], box[3], box[0], box[3], 0}));

    // On the loading screen: the same record, with its texture in the pack.
    splash::Scene ld = sc;
    ld.canvases[0].name = "Loading";
    ld.settings.loadingCanvas = "Loading";
    const splash::ExportResult lr = splash::exportLoaderPack(ld, project, project / "t.loading");
    CHECK(lr.ok() && lr.warnings.empty());
    const std::string l = readAll(project / "t.loading");
    if (!lr.ok() || l.size() < 64) return;
    const size_t lels = elements(l, size_t(rd32(l, 12)));
    const size_t l3 = record(l, lels, 3), lim = lels + 4 * 48 + 24;
    CHECK(uint8_t(l[l3 + 21]) == uint8_t(b[f3 + 21]) && bytes(l, l3 + 22, 6) == bytes(l, lim, 6));

    // The primitive buffer: 28 + 8 a plain triangle, 40 + 8 a textured one.
    auto need = [&](std::vector<UIElement> v) {
        splash::Scene x = sc;
        x.canvases[0].elements = std::move(v);
        return splash::exportSplashpack(x, project, project / "b.splashpack").stats.bumpAllocatorNeed;
    };
    const uint32_t none = need({});
    CHECK(need({flat}) - none == 36 && need({tex}) - none == 48);
}

TEST(UiCanvas, testUiTriangleSheet) {
    using namespace roomtest;
    namespace fs = std::filesystem;
    const fs::path project = g_outDir / "uitriangle-sheet";
    fs::remove_all(project);
    fs::create_directories(project);
    fs::copy(fs::path(SPLASHEDIT_SOURCE_DIR) / "examples" / "courtyard", project, fs::copy_options::recursive);
    saveGradient(project / "grad.png", 32);
    splash::Scene sc = splash::loadScene(project / "courtyard.scene");
    sc.fonts.clear();
    splash::SpriteSheet sheet;
    sheet.name = "hero";
    sheet.texture = "grad.png";
    sc.spriteSheets = {sheet};
    UIElement t = triangle("t", 0, 0, 16, 16);
    t.sheet = "hero";
    t.cell = 3;
    sc.canvases = sceneOf({t}).canvases;
    CHECK(splash::exportSplashpack(sc, project, project / "s.splashpack").ok());
    const std::string b = readAll(project / "s.splashpack");
    if (b.size() < 200) return;
    const size_t els = size_t(rd32(b, size_t(rd32(b, 96)))), at = size_t(rd32(b, els + 24));
    CHECK(at + 36 <= b.size() && (uint8_t(b[at + 21]) & 1));
    // Cell 3 is the lower right 16x16 of the sheet: its apex is 8 texels right of the cell's corner.
    const int u = uint8_t(b[at + 29]) - uint8_t(b[at + 33]), v = uint8_t(b[at + 32]) - uint8_t(b[at + 30]);
    CHECK(u == 8 && v == 15 && uint8_t(b[at + 33]) >= 16 && uint8_t(b[at + 30]) >= 16);
    // A cell the sheet does not have is refused, and a renamed sheet is followed.
    sc.canvases[0].elements[0].cell = 4;
    CHECK(hasError(splash::exportSplashpack(sc, project, project / "s.splashpack"), "outside sprite sheet 'hero'"));
    editor::Document d;
    d.reset(sc);
    CHECK(d.editSpriteSheets([](std::vector<splash::SpriteSheet>& v) { v[0].name = "villain"; }) &&
          d.scene().canvases[0].elements[0].sheet == "villain");
    CHECK(editor::uic::setImageCell(d, 0, 0, 2) &&
          editor::uic::imageSheet(d.scene(), d.scene().canvases[0].elements[0]));
}

TEST(UiCanvas, testUiTriangleEdit) {
    using namespace editor::uic;
    const Screen s;
    editor::Document d;
    d.reset(sceneOf({}));
    CHECK(addElement(d, 0, UIElementType::Triangle, s) == 0);
    const UIElement& e = d.scene().canvases[0].elements[0];
    CHECK(e.name == "Triangle" && e.points == UIElement().points && !e.uv && e.texture.empty());
    CHECK(elementProblems(d, 0, 0, s).empty());
    // Picked by its shape: not in the rect's empty corner.
    const Rect r = layout(e, s);
    CHECK(hitTest(d.scene().canvases[0], s, r.x + r.w * 0.5f, r.y + r.h * 0.5f, 1) == 0);
    CHECK(hitTest(d.scene().canvases[0], s, r.x + 3.f, r.y + 3.f, 1) == -1);
    // The round handles sit inside the points, clear of the rect's corners.
    for (int i = 0; i < 3; i++) {
        const auto k = pointKnob(e, r, i, 6);
        CHECK(hitPointHandle(e, r, k[0], k[1], 6, 2) == Handle(int(Handle::PointA) + i));
        CHECK(hitHandle(r, k[0], k[1], 2) == Handle::Move);
    }
    CHECK(hitPointHandle(e, r, float(r.right()), float(r.bottom()), 6, 2) == Handle::None);
    // At two screen pixels to a canvas pixel (the view's sizes over 2): a
    // small one has no point handles and moves by its middle; a corner of the
    // rect goes before a point in it.
    CHECK(pointHandlesFit(r, 20) && !pointHandlesFit({0, 0, 40, 19}, 20));
    const auto small = [&](float x, float y) { return hitTriangleHandle(e, {0, 0, 12, 12}, x, y, 2.5f, 7, 3.5f, 20); };
    CHECK(small(6, 6) == Handle::Move && small(6, 3) == Handle::Move && small(12, 12) == Handle::BottomRight);
    const auto kb = pointKnob(e, r, 1, 7);
    CHECK(hitTriangleHandle(e, r, kb[0], kb[1], 2.5f, 7, 3.5f, 20) == Handle::PointB);
    CHECK(hitTriangleHandle(e, r, float(r.right()), float(r.bottom()), 2.5f, 0, 3.5f, 20) == Handle::BottomRight);
    // A drag of a point is one undo step.
    for (int x = 1; x <= 5; x++)
        CHECK(editElement(
            d, 0, 0, [&](UIElement& el) { setTrianglePoint(el, 1, r.right() - x, r.bottom(), s); }, "drag"));
    d.endMerge();
    CHECK(splash::uiTrianglePoints(d.scene().canvases[0].elements[0], r.x, r.y, r.w, r.h)[1][0] == r.right() - 5);
    CHECK(d.undo() && d.scene().canvases[0].elements[0].points == UIElement().points);
    // Its colours and texture points are edits too.
    CHECK(editElement(d, 0, 0, [](UIElement& el) { el.vertexColors[0] = {1, 1, 1}; }));
    CHECK(editElement(d, 0, 0, [](UIElement& el) { el.uv = {{{0, 0}, {1, 0}, {0, 1}}}; }));
    // Problems: points on one line, partly off the screen (not "squashed"), too big.
    CHECK(editElement(d, 0, 0, [](UIElement& el) { el.points = {{{0, 0}, {0.5f, 0.5f}, {1, 1}}}; }));
    std::vector<Problem> p = elementProblems(d, 0, 0, s);
    CHECK(p.size() == 1 && p[0].title == "Flat triangle");
    CHECK(editElement(d, 0, 0, [](UIElement& el) { el.points = UIElement().points, el.rect = {-10, 0, 64, 64}; }));
    p = elementProblems(d, 0, 0, s);
    CHECK(p.size() == 1 && p[0].title == "Partly off screen");
    CHECK((drawn(d.scene().canvases[0].elements[0], s) == Rect{-10, 0, 64, 64}));
    CHECK(applyFix(d, 0, 0, p[0].fix, s) && elementProblems(d, 0, 0, s).empty());
    CHECK(editElement(d, 0, 0, [](UIElement& el) { el.rect = {-400, 0, 1100, 64}; }));
    p = elementProblems(d, 0, 0, s);
    CHECK(p.size() == 1 && p[0].title == "Too big");
}

TEST(UiCanvas, testUiTriangleRender) {
    using namespace editor::uic;
    namespace fs = std::filesystem;
    const Screen s;
    const fs::path dir = g_outDir / "uitriangle-render";
    fs::create_directories(dir);
    saveGradient(dir / "grad.png", 32);
    Assets assets;
    assets.refresh(dir, 0);
    UIElement flat = triangle("flat", 0, 0, 40, 40);
    flat.points = {{{0, 0}, {1, 0}, {0, 1}}};
    flat.color = {1, 0.5f, 0};
    UIElement shaded = flat;
    shaded.rect = {50, 0, 40, 40};
    shaded.color = {1, 1, 1};
    shaded.vertexColors = {{{0.5f, 0, 0}, {0, 0.5f, 0}, {0, 0, 0.5f}}};
    UIElement off = flat;
    off.rect = {-20, 100, 40, 40};
    UIElement tex = triangle("tex", 100, 0, 32, 32);
    tex.color = {0.5f, 0.5f, 0.5f};
    tex.texture = "grad.png";
    tex.points = {{{0, 0}, {1, 0}, {0, 1}}};
    UIElement half = tex;
    half.rect = {150, 0, 32, 32};
    half.blend = UIBlend::Half;
    UIElement under = uiBox("under", 150, 0, 32, 32);
    under.color = {0, 0, 0};
    UIElement image = uiBox("image", 100, 50, 32, 32);
    image.type = UIElementType::Image;
    image.color = tex.color;
    image.texture = tex.texture;
    const splash::Scene sc = sceneOf({flat, shaded, off, tex, under, half, image});
    std::vector<uint8_t> cov;
    const std::vector<uint32_t> px = render(sc, {true}, s, assets, 0, &cov);
    auto at = [&](int x, int y) { return px[size_t(y) * 320 + size_t(x)]; };
    auto lit = [&](int x, int y) { return cov[size_t(y) * 320 + size_t(x)] != 0; };
    auto five = [&](int x, int y) {
        const uint32_t p = at(x, y);
        return std::array<int, 3>{int(p & 0xff) >> 3, int((p >> 8) & 0xff) >> 3, int((p >> 16) & 0xff) >> 3};
    };
    // Row y of the right-angled 40 px triangle is 40 - y pixels: the GPU leaves
    // out the pixels on its right and bottom edges.
    int wrong = 0;
    for (int y = 0; y < 42; y++)
        for (int x = 0; x < 42; x++) wrong += lit(x, y) != (x + y < 40);
    CHECK(wrong == 0);
    CHECK((five(5, 5) == std::array<int, 3>{31, 16, 0}));
    // Gouraud: each corner its own colour, the middle a mix.
    CHECK((five(50, 0) == std::array<int, 3>{31, 0, 0}));
    CHECK(five(88, 0)[1] >= 29 && five(88, 0)[0] <= 1 && five(50, 38)[2] >= 29);
    CHECK(five(63, 13)[0] >= 9 && five(63, 13)[1] >= 9 && five(63, 13)[2] >= 9);
    // Off the left edge it is cut there, not squashed: x + 20 + y' < 40.
    wrong = 0;
    for (int y = 0; y < 42; y++)
        for (int x = 0; x < 42; x++) wrong += lit(x, 100 + y) != (x + 20 + y < 40);
    CHECK(wrong == 0);
    // At 1:1 each pixel is the Image's own: one texel per pixel.
    wrong = 0;
    for (int y = 0; y < 32; y++)
        for (int x = 0; x + y < 32; x++) wrong += at(100 + x, y) != at(100 + x, 50 + y);
    CHECK(wrong == 0 && at(100, 0) != at(130, 0));
    // Half over black: each channel halved.
    for (int x : {2, 20, 30}) {
        const auto a = five(100 + x, 0), h = five(150 + x, 0);
        for (size_t k = 0; k < 3; k++) CHECK(h[k] == a[k] / 2);
    }
}

// The preview against psxsplash's own frame of ui/triangle.scene, taken in
// pcsx-redux: the flat, gouraud and 1:1 textured triangles and the one cut by
// the screen's edge are the same pixels in 15-bit colour. In the scaled one
// pcsx-redux takes the other texel at some exact half texels, and it shades a
// textured gouraud triangle two pixels at a time (gpu_raster.hh, reduxPairs), so
// for that one only its outline is compared.
TEST(UiCanvas, testUiTriangleMatchesRuntime) {
    using namespace editor::uic;
    const std::filesystem::path dir = std::filesystem::path(SPLASHEDIT_SOURCE_DIR) / "tests" / "ui";
    const splash::Scene sc = splash::loadScene(dir / "triangle.scene");
    Assets assets;
    assets.refresh(dir, 0);
    const std::vector<uint32_t> px = render(sc, {true}, Screen{}, assets, 0xff000000u);
    const splash::Image ref = splash::loadImage(dir / "triangle-runtime.png");
    CHECK(ref.width == 320 && ref.height == 240);
    if (ref.width != 320 || ref.height != 240) return;
    const std::array<int, 3> back{3, 4, 7};
    auto count = [&](int x0, int y0, int w, int h, bool outline) {
        int differ = 0;
        for (int y = y0; y < y0 + h; y++)
            for (int x = x0; x < x0 + w; x++) {
                const splash::Image::Px& p = ref.pixels[size_t(239 - y) * 320 + size_t(x)];  // rows bottom-up
                const uint32_t e = px[size_t(y) * 320 + size_t(x)];
                const std::array<int, 3> want{int(std::lround(p.r * 31)), int(std::lround(p.g * 31)),
                                              int(std::lround(p.b * 31))};
                const std::array<int, 3> got{int(e & 0xff) >> 3, int((e >> 8) & 0xff) >> 3, int((e >> 16) & 0xff) >> 3};
                differ += outline ? (want == back) != (got == back) : want != got;
            }
        return differ;
    };
    CHECK(count(0, 0, 220, 100, false) == 0);       // flat, gouraud
    CHECK(count(0, 100, 100, 140, false) == 0);     // textured, edge
    CHECK(count(100, 100, 120, 140, false) <= 20);  // half
    CHECK(count(220, 0, 100, 240, true) == 0);      // shaded
}
