#include "test_helpers.hh"

using namespace edtest;

// What several selected elements share (#364): a value when all agree, else
// mixed; the fields of one type only when all are of it; an edit through the
// multi inspector sets it on all of them as one undo step.
void testUiMultiEdit() {
    using namespace editor::uic;
    using splash::UIElement;
    using splash::UIElementType;
    splash::Scene sc;
    splash::UICanvas cv;
    cv.name = "hud";
    auto add = [&](UIElementType t, const char* name, std::array<float, 3> col) {
        UIElement e = uiBox(name, 0, 0, 10, 10);
        e.type = t;
        e.color = col;
        cv.elements.push_back(e);
    };
    add(UIElementType::Text, "t0", {1, 1, 1});           // 0
    add(UIElementType::Text, "t1", {1, 0, 0});           // 1
    add(UIElementType::Text, "t2", {1, 1, 1});           // 2
    add(UIElementType::Box, "box", {1, 1, 1});           // 3
    add(UIElementType::Progress, "bar", {0, 1, 0});      // 4
    add(UIElementType::Image, "img", {.5f, .5f, .5f});   // 5
    add(UIElementType::Image, "img2", {.5f, .5f, .5f});  // 6
    add(UIElementType::Line, "line", {1, 1, 0});         // 7
    cv.elements[1].font = "big";
    cv.elements[2].visible = false;
    cv.elements[6].sheet = "walk";
    sc.canvases.push_back(cv);
    auto colourOf = [](const UIElement& e) { return e.color; };
    auto visibleOf = [](const UIElement& e) { return e.visible; };
    auto fontOf = [](const UIElement& e) { return e.font; };

    // Shared or mixed.
    CHECK((sharedValue(cv, {0, 2}, colourOf) == std::array<float, 3>{1, 1, 1}));
    CHECK(!sharedValue(cv, {0, 1, 2}, colourOf));  // t1 is red: mixed
    CHECK(sharedValue(cv, {0, 1}, visibleOf) == true && !sharedValue(cv, {0, 1, 2}, visibleOf));
    CHECK(!sharedValue(cv, {0, 1}, fontOf) && sharedValue(cv, {0, 2}, fontOf) == std::string());
    CHECK(sharedValue(cv, {1}, fontOf) == std::string("big"));
    CHECK(!sharedValue(cv, {}, colourOf) && !sharedValue(cv, {0, 99}, colourOf) && !sharedValue(cv, {-1}, visibleOf));

    // Which fields show, by the types selected.
    const SharedFields texts = sharedFields(cv, {0, 1, 2});
    CHECK(texts.look && texts.text && texts.size && !texts.blend && !texts.image && !texts.progress);
    CHECK(std::string(texts.colourLabel) == "Colour");
    const SharedFields mixedTypes = sharedFields(cv, {0, 3});  // a text and a box
    CHECK(mixedTypes.look && mixedTypes.size && !mixedTypes.text && !mixedTypes.blend &&
          std::string(mixedTypes.colourLabel) == "Colour");
    const SharedFields blends = sharedFields(cv, {3, 4, 7});  // box, bar, line: all blend; the line has no size
    CHECK(blends.blend && !blends.size && !blends.progress);
    const SharedFields bars = sharedFields(cv, {4});
    CHECK(bars.progress && bars.blend && std::string(bars.colourLabel) == "Fill");
    CHECK(sharedFields(cv, {5}).image && std::string(sharedFields(cv, {5}).colourLabel) == "Tint");
    const SharedFields images = sharedFields(cv, {5, 6});  // one shows a sheet: no bit depth or cutout
    CHECK(!images.image && std::string(images.colourLabel) == "Tint");
    CHECK(!sharedFields(cv, {}).look && !sharedFields(cv, {0, 42}).look);
    sc.canvases[0].elements[3].unknown = "{}";
    CHECK(!sharedFields(sc.canvases[0], {0, 3}).look && !sharedFields(sc.canvases[0], {3, 4}).blend);
    sc.canvases[0].elements[3].unknown.clear();

    // One colour edit on three texts: all of them, one step; undo puts each back.
    editor::Document d;
    d.reset(sc);
    d.selectUi(selectionOf(0, {0, 1, 2}));
    const std::vector<int> sel = selectedElements(d);
    CHECK(editElements(d, 0, sel, [](UIElement& e, size_t) { e.color = {0, 0, 1}; }));
    const splash::UICanvas& now = d.scene().canvases[0];
    CHECK((sharedValue(now, sel, colourOf) == std::array<float, 3>{0, 0, 1}));
    CHECK(now.elements[3].color == (std::array<float, 3>{1, 1, 1}) && d.historySize() == 1 &&
          selectedElements(d) == sel);
    CHECK(d.undo() && !sharedValue(d.scene().canvases[0], sel, colourOf));
    CHECK(d.scene().canvases[0].elements[1].color == (std::array<float, 3>{1, 0, 0}) && !d.canUndo());
    // A mixed switch: one click shows all; a font pick sets every one.
    CHECK(editElements(d, 0, sel, [](UIElement& e, size_t) { e.visible = true; }) && d.historySize() == 1);
    CHECK(sharedValue(d.scene().canvases[0], sel, visibleOf) == true);
    CHECK(editElements(d, 0, sel, [](UIElement& e, size_t) { e.font = "big"; }) && d.historySize() == 2);
    CHECK(sharedValue(d.scene().canvases[0], sel, fontOf) == std::string("big"));
    // A picker drag over many frames merges into one step.
    for (int i = 1; i <= 4; i++)
        editElements(d, 0, sel, [i](UIElement& e, size_t) { e.color = {i / 4.0f, 0, 0}; }, "uicolcol");
    d.endMerge();
    CHECK(d.historySize() == 3 && (sharedValue(d.scene().canvases[0], sel, colourOf) == std::array<float, 3>{1, 0, 0}));
    CHECK(d.undo() && !sharedValue(d.scene().canvases[0], sel, colourOf));
}

void testUiProblems() {
    using namespace editor::uic;
    const Screen s;
    auto titles = [](const std::vector<Problem>& ps) {
        std::string t;
        for (const Problem& p : ps) t += p.title + ";";
        return t;
    };
    editor::Document d;
    splash::Scene sc = uiScene();
    auto& els = sc.canvases[0].elements;
    els.push_back(uiBox("off", 400, 10, 20, 20));    // 4
    els.push_back(uiBox("right", 310, 10, 20, 20));  // 5
    els.push_back(uiBox("left", -4, 10, 20, 20));    // 6
    splash::UIElement t = uiBox("t", 0, 0, 100, 16);
    t.type = splash::UIElementType::Text;
    t.text = std::string(70, 'a');
    t.font = "nope";
    els.push_back(t);  // 7
    d.reset(sc);
    CHECK(elementProblems(d, 0, 0, s).empty());
    const std::vector<Problem> off = elementProblems(d, 0, 4, s);
    CHECK(titles(off) == "Off screen;");
    CHECK(off[0].body.find("300, 10") != std::string::npos);  // says where to put it
    const std::vector<Problem> right = elementProblems(d, 0, 5, s);
    CHECK(titles(right) == "Past the right edge;" && right[0].body.find("10 px left") != std::string::npos);
    CHECK(titles(elementProblems(d, 0, 6, s)) == "Cut by the left edge;");
    CHECK(titles(elementProblems(d, 0, 7, s)) == "Text too long;No such font;");
    CHECK(elementProblems(d, 0, 7, s)[0].body.find("by 7") != std::string::npos);
    // The one-click fixes, one undo step each.
    CHECK(off[0].fix == Fix::MoveOnScreen && applyFix(d, 0, 4, off[0].fix, s));
    CHECK((layout(d.scene().canvases[0].elements[4], s) == Rect{300, 10, 20, 20}));
    CHECK(elementProblems(d, 0, 4, s).empty());
    CHECK(applyFix(d, 0, 6, Fix::MoveOnScreen, s) && layout(d.scene().canvases[0].elements[6], s).x == 0);
    CHECK(applyFix(d, 0, 7, Fix::TrimText, s) && d.scene().canvases[0].elements[7].text.size() == 63);
    CHECK(applyFix(d, 0, 7, Fix::SystemFont, s) && elementProblems(d, 0, 7, s).empty());
    CHECK(!applyFix(d, 0, 7, Fix::SystemFont, s));  // nothing left to fix: no step
    CHECK(d.historySize() == 4 && d.undo() && d.scene().canvases[0].elements[7].font == "nope");
    editElement(d, 0, 7, [](splash::UIElement& e) { e.text = "caf\xc3\xa9!"; });
    CHECK(applyFix(d, 0, 7, Fix::AsciiText, s) && d.scene().canvases[0].elements[7].text == "caf?!");
    // Over the 256-element budget: the elements past it say so, and the canvas.
    sc = uiScene();
    for (int i = 0; i < 260; i++) sc.canvases[1].elements.push_back(uiBox("n", 0, 0, 4, 4));
    d.reset(sc);
    CHECK(titles(elementProblems(d, 1, 0, s)).empty());
    CHECK(titles(elementProblems(d, 1, 260, s)) == "Over the element budget;Over the canvas budget;");
    CHECK(elementProblems(d, 1, 260, s)[0].body.find("Delete 9") != std::string::npos);
    CHECK(titles(canvasProblems(d, 1)) == "Too many elements;Over the element budget;");
    CHECK(canvasProblems(d, 0).size() == 1);
}

void testUiRender() {
    using namespace editor::uic;
    const Screen s;
    splash::Scene sc = uiScene();
    sc.canvases[0].elements[0].color = {1, 0, 0};
    sc.canvases[0].elements[1].color = {0, 1, 0};
    splash::UIElement bar = uiBox("bar", 0, 100, 100, 4);
    bar.type = splash::UIElementType::Progress;
    bar.value = 30;
    bar.color = {0, 0, 1};
    bar.background = {0.5f, 0.5f, 0.5f};
    sc.canvases[0].elements.push_back(bar);
    splash::UIElement text = uiBox("text", 0, 150, 100, 16);
    text.type = splash::UIElementType::Text;
    text.text = "A";
    sc.canvases[0].elements.push_back(text);
    Assets assets;
    assets.refresh(g_outDir, 0);
    const uint32_t bg = 0xff102030;
    std::vector<uint8_t> cov;
    std::vector<uint32_t> px = render(sc, {true, false}, s, assets, bg, &cov);
    auto at = [&](int x, int y) { return px[size_t(y) * 320 + size_t(x)]; };
    CHECK(px.size() == 320u * 240u && cov.size() == px.size());
    CHECK(at(10, 10) == 0xff0000ffu);                  // red back box (0xAABBGGRR)
    CHECK(at(60, 30) == 0xff00ff00u);                  // green front box over it
    CHECK(at(160, 30) == bg && !cov[30 * 320 + 160]);  // hidden box not drawn
    CHECK(at(200, 100) == 0xffffffffu && at(300, 200) == 0xffffffffu &&
          at(250, 150) == 0xffffffffu);                               // line, both ends
    CHECK(at(29, 101) == 0xffff0000u && at(30, 101) == 0xff848484u);  // 30% fill, 0.5 grey as 5-bit
    CHECK(at(15, 175) == bg);                                         // the menu canvas is not shown
    // System font 'A': the left stroke at column 1 from row 2, the hole at 3..4.
    CHECK(at(1, 152) == 0xffffffffu && at(3, 154) == bg);
    std::vector<uint32_t> both = render(sc, {true, true}, s, assets, bg);
    CHECK(both[15 * 320 + 15] == 0xffffffffu);
    // Canvases by sortOrder: menu first in the list but drawn behind once hud sorts higher.
    sc.canvases[1].elements[0].rect = {5, 5, 20, 20};
    sc.canvases[1].elements[0].color = {0, 0, 1};
    std::vector<uint32_t> over = render(sc, {true, true}, s, assets, bg);
    CHECK(over[10 * 320 + 10] == 0xffff0000u);  // menu (later) in front at equal sortOrder
    sc.canvases[0].sortOrder = 5;
    std::vector<uint32_t> under = render(sc, {true, true}, s, assets, bg);
    CHECK(under[10 * 320 + 10] == 0xff0000ffu);
    // An image: a red, green, blue strip stretched over 6x2, tinted by colour / 128.
    splash::Image img;
    img.width = 3;
    img.height = 1;
    img.pixels = {{1, 0, 0, 1}, {0, 1, 0, 1}, {0, 0, 1, 1}};
    std::filesystem::create_directories(g_outDir);
    splash::savePng(img, g_outDir / "uitex.png");
    splash::Scene isc;
    isc.canvases.resize(1);
    splash::UIElement im = uiBox("im", 10, 10, 6, 2);
    im.type = splash::UIElementType::Image;
    im.texture = "uitex.png";
    im.bitDepth = splash::BitDepth::Bpp16;
    im.color = {0.5f, 0.5f, 0.5f};
    isc.canvases[0].elements.push_back(im);
    std::vector<uint32_t> ip = render(isc, {true}, s, assets, bg);
    auto iat = [&](int x, int y) { return ip[size_t(y) * 320 + size_t(x)]; };
    // At 2x the UVs end on the last texel, rounded to nearest: red, red, green, green, green, blue.
    CHECK(iat(10, 10) == 0xff0000ffu && iat(11, 11) == 0xff0000ffu);
    CHECK(iat(12, 10) == 0xff00ff00u && iat(14, 11) == 0xff00ff00u);
    CHECK(iat(15, 10) == 0xffff0000u && iat(15, 11) == 0xffff0000u && iat(16, 10) == bg);
    isc.canvases[0].elements[0].color = {0.25f, 0.25f, 0.25f};  // tint 64: half as bright
    std::vector<uint32_t> dim = render(isc, {true}, s, assets, bg);
    CHECK(dim[10 * 320 + 10] == 0xff00007bu);
    CHECK(textWidth(sc, assets, "", "Hello") == 40);
}

// The scene file keeps each mode under "blend" and writes nothing for Opaque.
void testUiBlendSaveLoad() {
    namespace fs = std::filesystem;
    const fs::path dir = g_outDir / "uiblend";
    fs::remove_all(dir);
    fs::create_directories(dir);
    auto slurp = [](const fs::path& f) { return fileBytes(f); };
    auto count = [](const std::string& text, const std::string& what) {
        int n = 0;
        for (size_t at = text.find(what); at != std::string::npos; at = text.find(what, at + 1)) n++;
        return n;
    };
    splash::Scene sc;
    splash::UICanvas cv;
    cv.name = "hud";
    for (int i = 0; i < 5; i++) {
        splash::UIElement e = uiBox(("b" + std::to_string(i)).c_str(), i * 20, 0, 16, 16);
        e.blend = kAllBlends[i];
        cv.elements.push_back(e);
    }
    sc.canvases.push_back(cv);
    splash::saveScene(sc, dir / "blend.scene");
    const std::string text = slurp(dir / "blend.scene");
    CHECK(count(text, "\"blend\"") == 4);
    CHECK(text.find("\"opaque\"") == std::string::npos);
    for (const char* name : {"\"half\"", "\"add\"", "\"subtract\"", "\"addQuarter\""}) CHECK(count(text, name) == 1);
    const splash::Scene back = splash::loadScene(dir / "blend.scene");
    CHECK(back.canvases.size() == 1 && back.canvases[0].elements.size() == 5);
    if (back.canvases.size() == 1 && back.canvases[0].elements.size() == 5)
        for (int i = 0; i < 5; i++) {
            const splash::UIElement& e = back.canvases[0].elements[size_t(i)];
            CHECK(e.blend == kAllBlends[i] && e.extra.empty());
        }
    // A scene of only opaque elements has no "blend" at all.
    splash::Scene plain = sc;
    for (splash::UIElement& e : plain.canvases[0].elements) e.blend = splash::UIBlend::Opaque;
    splash::saveScene(plain, dir / "plain.scene");
    CHECK(slurp(dir / "plain.scene").find("blend") == std::string::npos);
    // An explicit "opaque" reads as Opaque, is not kept as an unknown key and
    // is not written back.
    {
        std::string t = slurp(dir / "blend.scene");
        const size_t at = t.find("\"half\"");
        CHECK(at != std::string::npos);
        if (at != std::string::npos) t.replace(at, std::strlen("\"half\""), "\"opaque\"");
        std::ofstream(dir / "explicit.scene", std::ios::binary) << t;
    }
    const splash::Scene ex = splash::loadScene(dir / "explicit.scene");
    CHECK(ex.canvases[0].elements[1].blend == splash::UIBlend::Opaque && ex.canvases[0].elements[1].extra.empty());
    splash::saveScene(ex, dir / "explicit2.scene");
    CHECK(count(slurp(dir / "explicit2.scene"), "\"blend\"") == 3);
    // A name this build does not know fails the load rather than reading as opaque.
    {
        std::string t = slurp(dir / "blend.scene");
        const size_t at = t.find("\"subtract\"");
        if (at != std::string::npos) t.replace(at, std::strlen("\"subtract\""), "\"multiply\"");
        std::ofstream(dir / "bad.scene", std::ios::binary) << t;
    }
    bool threw = false;
    try {
        splash::loadScene(dir / "bad.scene");
    } catch (const std::exception&) {
        threw = true;
    }
    CHECK(threw);
}

// The element flags byte: bit 0 visible, bits 1-3 the blend code, for every
// element but system-font text (psxsplash src/ui/uiblend.hh).
void testUiBlendExport() {
    namespace fs = std::filesystem;
    const fs::path project = fs::path(SPLASHEDIT_SOURCE_DIR) / "examples" / "courtyard";
    const fs::path dir = g_outDir / "uiblend";
    fs::create_directories(dir);
    splash::Scene sc = splash::loadScene(project / "courtyard.scene");
    sc.canvases.clear();
    sc.fonts.clear();
    splash::UICanvas cv;
    cv.name = "hud";
    splash::UIElement box = uiBox("box", 0, 0, 40, 40);
    box.blend = splash::UIBlend::Subtract;
    splash::UIElement line;
    line.type = splash::UIElementType::Line;
    line.name = "line";
    line.visible = false;
    line.to = {50, 50};
    line.blend = splash::UIBlend::Add;
    splash::UIElement image = uiBox("image", 50, 0, 16, 16);
    image.type = splash::UIElementType::Image;
    image.blend = splash::UIBlend::Half;
    splash::UIElement bar = uiBox("bar", 0, 60, 100, 8);
    bar.type = splash::UIElementType::Progress;
    bar.blend = splash::UIBlend::AddQuarter;
    splash::UIElement text = uiBox("text", 0, 80, 100, 16);
    text.type = splash::UIElementType::Text;
    text.text = "hi";
    text.blend = splash::UIBlend::Add;
    splash::UIElement plain = uiBox("plain", 0, 100, 8, 8);
    cv.elements = {box, line, image, bar, text, plain};
    sc.canvases.push_back(cv);
    const splash::ExportResult r = splash::exportSplashpack(sc, project, dir / "blend.splashpack");
    CHECK(r.ok());
    for (const std::string& e : r.errors) std::fprintf(stderr, "  export error: %s\n", e.c_str());
    std::ifstream in(dir / "blend.splashpack", std::ios::binary);
    const std::string b((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    CHECK(b.size() > 100);
    if (b.size() <= 100) return;
    const int canvases = uint8_t(b[92]) | (uint8_t(b[93]) << 8), fonts = uint8_t(b[94]);
    CHECK(canvases == 1 && fonts == 0);
    const size_t table = size_t(roomtest::rd32(b, 96)) + size_t(fonts) * 112;
    CHECK(table + 12 <= b.size() && uint8_t(b[table + 6]) == 6);
    if (table + 12 > b.size()) return;
    const size_t data = size_t(roomtest::rd32(b, table));
    CHECK(data + 6 * 48 <= b.size());
    if (data + 6 * 48 > b.size()) return;
    auto flags = [&](int i) { return int(uint8_t(b[data + size_t(i) * 48 + 1])); };
    CHECK(flags(0) == 0x07);  // visible Box, Subtract (3 << 1 | 1)
    CHECK(flags(1) == 0x04);  // hidden Line, Add (2 << 1)
    CHECK(flags(2) == 0x03);  // visible Image, Half (1 << 1 | 1)
    CHECK(flags(3) == 0x09);  // visible Progress, AddQuarter (4 << 1 | 1)
    CHECK(flags(4) == 0x01);  // visible Text in the system font: never blends
    CHECK(flags(5) == 0x01);  // visible Box, Opaque: as before blending
}

// Picking a blend in the inspector is one undo step, like the Colour edit;
// picking the one it has is none.
void testUiBlendEdit() {
    using namespace editor::uic;
    editor::Document d;
    d.reset(uiScene());
    CHECK(editElement(d, 0, 0, [](splash::UIElement& e) { e.blend = splash::UIBlend::Half; }));
    CHECK(d.historySize() == 1 && d.scene().canvases[0].elements[0].blend == splash::UIBlend::Half);
    CHECK(!editElement(d, 0, 0, [](splash::UIElement& e) { e.blend = splash::UIBlend::Half; }) && d.historySize() == 1);
    CHECK(d.undo() && d.scene().canvases[0].elements[0].blend == splash::UIBlend::Opaque);
    CHECK(d.redo() && d.scene().canvases[0].elements[0].blend == splash::UIBlend::Half);
}

// A Text element's alignment: in the scene file, in the pack and in the preview.
void testUiTextAlign() {
    using namespace editor::uic;
    namespace fs = std::filesystem;
    const fs::path project = fs::path(SPLASHEDIT_SOURCE_DIR) / "examples" / "courtyard";
    const fs::path dir = g_outDir / "uialign";
    fs::create_directories(dir);
    splash::Scene sc = splash::loadScene(project / "courtyard.scene");
    sc.canvases.clear();
    sc.fonts.clear();
    splash::UICanvas cv;
    cv.name = "hud";
    for (int i = 0; i < 3; i++) {
        splash::UIElement t = uiBox(("t" + std::to_string(i)).c_str(), 10, 20 * i, 100, 16);
        t.type = splash::UIElementType::Text;
        t.text = "Hi";
        t.color = {1, 1, 1};
        t.align = splash::UITextAlign(i);
        cv.elements.push_back(t);
    }
    sc.canvases.push_back(cv);
    const std::vector<splash::UIElement>& els = sc.canvases[0].elements;
    const Screen s;
    CHECK(textLeft(els[0], s, 16) == 10 && textLeft(els[1], s, 16) == 52 && textLeft(els[2], s, 16) == 94);
    CHECK(textLeft(els[1], s, 17) == 51);    // rounds as psxsplash does
    CHECK(textLeft(els[1], s, 200) == -40);  // too long: over both ends
    splash::UIElement off = els[1];
    off.rect[0] = -20;
    CHECK(textLeft(off, s, 16) == 22);  // of the whole rect, not of what is on the screen
    splash::UIElement wide = els[2];
    wide.rect = {0, 0, -10, 16};
    wide.anchorMax = {1, 0};
    CHECK(textLeft(wide, s, 16) == s.w - 10 - 16);

    // A rect past the screen's edge, or of no width, is no mistake for them.
    const auto problemsAt = [&](int x, int w, splash::UITextAlign align) {
        splash::Scene one = sc;
        one.canvases[0].elements[0].rect = {x, 0, w, 16};
        one.canvases[0].elements[0].align = align;
        editor::Document d;
        d.reset(one);
        return elementProblems(d, 0, 0, s).size();
    };
    using enum splash::UITextAlign;
    CHECK(problemsAt(-20, 100, Left) == 1 && problemsAt(-20, 100, Centre) == 0);
    CHECK(problemsAt(300, 100, Left) == 1 && problemsAt(300, 100, Right) == 0);
    CHECK(problemsAt(160, 0, Left) == 1 && problemsAt(160, 0, Centre) == 0);
    CHECK(problemsAt(400, 100, Centre) == 1 && problemsAt(-200, 100, Centre) == 1);

    // Setting it is an edit.
    editor::Document d;
    d.reset(sc);
    CHECK(editElement(d, 0, 0, [](splash::UIElement& e) { e.align = splash::UITextAlign::Right; }) &&
          d.historySize() == 1);

    // Drawn there: the columns with ink, for each.
    Assets assets;
    const uint32_t bg = 0xff808080u;
    const std::vector<uint32_t> px = render(sc, {true}, s, assets, bg);
    const int from[] = {10, 52, 94};
    for (int i = 0; i < 3; i++) {
        int x0 = s.w, x1 = -1;
        for (int y = 20 * i; y < 20 * i + 16; y++)
            for (int x = 0; x < s.w; x++)
                if (px[size_t(y) * size_t(s.w) + size_t(x)] != bg) x0 = std::min(x0, x), x1 = std::max(x1, x);
        CHECK(x0 >= from[i] && x0 < from[i] + 4 && x1 > x0 && x1 < from[i] + 16);
    }

    splash::saveScene(sc, dir / "align.scene");
    const std::string text = fileBytes(dir / "align.scene");
    CHECK(text.find("\"align\": \"center\"") != std::string::npos &&
          text.find("\"align\": \"right\"") != std::string::npos);
    CHECK(text.find("\"left\"") == std::string::npos);
    const splash::Scene back = splash::loadScene(dir / "align.scene");
    for (size_t i = 0; i < 3; i++)
        CHECK(back.canvases[0].elements[i].align == splash::UITextAlign(i) &&
              back.canvases[0].elements[i].extra.empty());

    const splash::ExportResult r = splash::exportSplashpack(sc, project, dir / "align.splashpack");
    CHECK(r.ok());
    const std::string b = fileBytes(dir / "align.splashpack");
    CHECK(b.size() > 100);
    if (b.size() <= 100) return;
    const size_t table = size_t(roomtest::rd32(b, 96)), data = size_t(roomtest::rd32(b, table));
    CHECK(data + 3 * 48 <= b.size());
    if (data + 3 * 48 > b.size()) return;
    // The type data is 24 bytes into the element: the font, then the alignment.
    for (size_t i = 0; i < 3; i++) CHECK(b[data + i * 48 + 24] == 0 && size_t(b[data + i * 48 + 25]) == i);
}

// The canvas preview blends with the GPU's math: over a drawn element on its
// 15-bit colour, over the backdrop on 8-bit channels.
void testUiBlendRender() {
    using namespace editor::uic;
    const Screen s;
    // An opaque box at 0..99 x 0..49 of 15-bit (16, 8, 4), then one box per
    // mode half over it (x 0..19 over it, 100..119 over the backdrop).
    splash::Scene sc;
    splash::UICanvas cv;
    cv.name = "hud";
    splash::UIElement under = uiBox("under", 0, 0, 100, 50);
    under.color = {16 * 8 / 255.0f, 8 * 8 / 255.0f, 4 * 8 / 255.0f};
    cv.elements.push_back(under);
    for (int i = 1; i < 5; i++) {
        splash::UIElement e = uiBox(("b" + std::to_string(i)).c_str(), 80, i * 10 - 10, 40, 10);
        e.color = {20 * 8 / 255.0f, 4 * 8 / 255.0f, 31 * 8 / 255.0f};  // 15-bit (20, 4, 31)
        e.blend = kAllBlends[i];
        cv.elements.push_back(e);
    }
    splash::UIElement img = uiBox("img", 200, 0, 10, 10);
    img.type = splash::UIElementType::Image;
    img.blend = splash::UIBlend::Half;
    cv.elements.push_back(img);
    sc.canvases.push_back(cv);
    Assets assets;
    assets.refresh(g_outDir, 0);
    std::vector<uint32_t> backdrop(320u * 240u, 0xff406080u);  // 8-bit (0x80, 0x60, 0x40), 0xAABBGGRR
    std::vector<uint8_t> cov;
    const std::vector<uint32_t> px = render(sc, {true}, s, assets, 0, &cov, nullptr, &backdrop);
    auto at = [&](int x, int y) { return px[size_t(y) * 320 + size_t(x)]; };
    auto ex = [](int c5) { return uint32_t((c5 << 3) | (c5 >> 2)); };
    auto rgb5 = [&](int r, int g, int b) { return 0xff000000u | (ex(b) << 16) | (ex(g) << 8) | ex(r); };
    auto rgb8 = [](int r, int g, int b) {
        auto c = [](int v) { return uint32_t(std::clamp(v, 0, 255)); };
        return 0xff000000u | (c(b) << 16) | (c(g) << 8) | c(r);
    };
    // Over the drawn box, B = (16, 8, 4), F = (20, 4, 31), 5-bit, clamped at 0..31.
    CHECK(at(90, 5) == rgb5(18, 6, 17));    // Half: (B + F) / 2
    CHECK(at(90, 15) == rgb5(31, 12, 31));  // Add: B + F
    CHECK(at(90, 25) == rgb5(0, 4, 0));     // Subtract: B - F
    CHECK(at(90, 35) == rgb5(21, 9, 11));   // AddQuarter: B + F / 4
    // Over the backdrop, B = (0x80, 0x60, 0x40), F = F widened: (165, 33, 255).
    const int fr = int(ex(20)), fg = int(ex(4)), fb = int(ex(31));
    CHECK(at(110, 5) == rgb8((0x80 + fr) / 2, (0x60 + fg) / 2, (0x40 + fb) / 2));
    CHECK(at(110, 15) == rgb8(0x80 + fr, 0x60 + fg, 0x40 + fb));
    CHECK(at(110, 25) == rgb8(0x80 - fr, 0x60 - fg, 0x40 - fb));
    CHECK(at(110, 35) == rgb8(0x80 + fr / 4, 0x60 + fg / 4, 0x40 + fb / 4));
    CHECK(cov[size_t(5) * 320 + 110] == 1);
    // Nothing drew outside: the background, not the backdrop.
    CHECK(at(300, 200) == 0u && cov[size_t(200) * 320 + 300] == 0);
    // Without a backdrop, `background` is what is behind.
    const std::vector<uint32_t> nb = render(sc, {true}, s, assets, 0xff406080u);
    CHECK(nb[size_t(25) * 320 + 110] == rgb8(0x80 - fr, 0x60 - fg, 0x40 - fb));
}

void testUiMatchesRuntime() {
    using namespace editor::uic;
    const std::filesystem::path dir = std::filesystem::path(SPLASHEDIT_SOURCE_DIR) / "tests" / "ui";
    splash::Scene sc = splash::loadScene(dir / "ui.scene");
    Assets assets;
    assets.refresh(dir, 0);
    std::vector<uint32_t> px = render(sc, {true}, Screen{}, assets, 0xff000000u);
    splash::Image ref = splash::loadImage(dir / "ui-runtime.png");
    CHECK(ref.width == 320 && ref.height == 240);
    if (ref.width != 320 || ref.height != 240) return;
    int differ = 0, lit = 0;
    for (int y = 0; y < 240; y++)
        for (int x = 0; x < 320; x++) {
            const splash::Image::Px& p = ref.pixels[size_t(239 - y) * 320 + size_t(x)];  // rows bottom-up
            const uint32_t e = px[size_t(y) * 320 + size_t(x)];
            const int want[3] = {int(std::lround(p.r * 31)), int(std::lround(p.g * 31)), int(std::lround(p.b * 31))};
            const int got[3] = {int(e & 0xff) >> 3, int((e >> 8) & 0xff) >> 3, int((e >> 16) & 0xff) >> 3};
            if (want[0] != got[0] || want[1] != got[1] || want[2] != got[2]) differ++;
            if (got[0] || got[1] || got[2]) lit++;
        }
    CHECK(differ == 0);
    CHECK(lit > 10000);
    if (differ) std::fprintf(stderr, "UI preview: %d pixels differ from the runtime frame\n", differ);
}

// The loader pack (scene_<i>.loading) read back the way psxsplash reads it:
// LoadingScreen::load / uploadTextures and UISystem::loadFromSplashpack.
void testLoaderPack() {
    using namespace roomtest;
    const fs::path src = SPLASHEDIT_SOURCE_DIR;
    const fs::path project = g_outDir / "loading";
    fs::remove_all(project);
    fs::create_directories(project);
    fs::copy(src / "examples" / "courtyard", project, fs::copy_options::recursive);
    fs::copy_file(src / "assets" / "fonts" / "Inter-Regular.ttf", project / "inter.ttf");
    splash::Image img;
    img.width = img.height = 16;
    for (int y = 0; y < 16; y++)
        for (int x = 0; x < 16; x++) img.pixels.push_back({float((x / 4) & 1), float((y / 4) & 1), 0.5f, 1});
    splash::savePng(img, project / "logo.png");

    splash::Scene scene = splash::loadScene(project / "courtyard.scene");
    splash::UIFont font;
    font.name = "inter";
    font.source = "inter.ttf";
    font.size = 12;
    scene.fonts.push_back(font);
    splash::UICanvas hud;
    hud.name = "hud";
    hud.elements.push_back(uiBox("hp", 4, 4, 40, 8));
    scene.canvases.push_back(hud);
    splash::UICanvas ld;
    ld.name = "Loading";
    ld.elements.push_back(uiBox("bg", 0, 0, 320, 240));
    ld.elements.back().color = {0.1f, 0.2f, 0.6f};
    splash::UIElement bar = uiBox("loading", 40, 200, 240, 8);
    bar.type = splash::UIElementType::Progress;
    ld.elements.push_back(bar);
    splash::UIElement text = uiBox("title", 40, 100, 200, 16);
    text.type = splash::UIElementType::Text;
    text.text = "Loading...";
    text.font = "inter";
    ld.elements.push_back(text);
    splash::UIElement im = uiBox("logo", 150, 40, 16, 16);
    im.type = splash::UIElementType::Image;
    im.texture = "logo.png";
    im.bitDepth = splash::BitDepth::Bpp4;
    ld.elements.push_back(im);
    scene.canvases.push_back(ld);
    scene.settings.loadingCanvas = "Loading";

    // Scene file round trip keeps the name; an unset one is not written.
    splash::saveScene(scene, project / "loading.scene");
    CHECK(splash::loadScene(project / "loading.scene").settings.loadingCanvas == "Loading");
    CHECK(readAll(project / "loading.scene").find("loadingCanvas") != std::string::npos);
    splash::Scene plain = scene;
    plain.settings.loadingCanvas.clear();
    splash::saveScene(plain, project / "plain.scene");
    CHECK(readAll(project / "plain.scene").find("loadingCanvas") == std::string::npos);

    const fs::path out = project / "scene_0.loading";
    splash::ExportResult r = splash::exportLoaderPack(scene, project, out);
    for (const std::string& e : r.errors) std::fprintf(stderr, "loader pack: %s\n", e.c_str());
    CHECK(r.ok());
    const std::string b = readAll(out);
    CHECK(b.size() > 16);
    if (!r.ok() || b.size() <= 16) return;
    auto in = [&](size_t off, size_t n) { return off != 0 && off % 2 == 0 && off + n <= b.size(); };
    auto fb = [](int x, int y, int w, int h) {
        auto hit = [&](int ax, int ay, int aw, int ah) {
            return ax < x + w && x < ax + aw && ay < y + h && y < ay + ah;
        };
        return hit(0, 0, 320, 240) || hit(0, 256, 320, 240);
    };
    CHECK(b[0] == 'L' && b[1] == 'P' && rd16(b, 2) == 2);
    const size_t fontCount = uint8_t(b[4]), canvasCount = uint8_t(b[5]);
    CHECK(fontCount == 1 && canvasCount == 1 && rd16(b, 6) == 320 && rd16(b, 8) == 240);
    const size_t atlasCount = uint8_t(b[10]), clutCount = uint8_t(b[11]);
    const size_t table = size_t(rd32(b, 12));
    CHECK(atlasCount == 1 && clutCount == 1);
    CHECK(in(table, fontCount * 112 + canvasCount * 12) && table % 4 == 0);
    int atlasX = -1, atlasY = -1, atlasW = 0;
    for (size_t i = 0; i < atlasCount; i++) {
        const size_t at = 16 + 12 * i;
        const size_t off = size_t(rd32(b, at));
        const int w = rd16(b, at + 4), h = rd16(b, at + 6), x = rd16(b, at + 8), y = rd16(b, at + 10);
        CHECK(in(off, size_t(w) * size_t(h) * 2));
        CHECK(w > 0 && h > 0 && x + w <= 1024 && y + h <= 512 && !fb(x, y, w, h));
        atlasX = x, atlasY = y, atlasW = w;
    }
    int clutX = -1, clutY = -1;
    for (size_t i = 0; i < clutCount; i++) {
        const size_t at = 16 + 12 * atlasCount + 12 * i;
        const size_t off = size_t(rd32(b, at));
        clutX = rd16(b, at + 4), clutY = rd16(b, at + 6);
        const int len = rd16(b, at + 8);
        CHECK(len >= 4 && len <= 16 && in(off, size_t(len) * 2));  // 4bpp, padded to 4 entries
        CHECK(clutX * 16 + len <= 1024 && clutY < 512 && !fb(clutX * 16, clutY, len, 1));
    }
    // Fonts: the sheet's 4bpp texels at dataOffset, 64 words x textureH (a
    // binary font: no palette).
    const std::vector<uint8_t> sheet = splash::buildFont(font, project).packed4bpp();
    for (size_t i = 0; i < fontCount; i++) {
        const size_t at = table + 112 * i;
        const int vx = rd16(b, at + 2), vy = rd16(b, at + 4), th = rd16(b, at + 6);
        const size_t off = size_t(rd32(b, at + 8)), size = size_t(rd32(b, at + 12));
        CHECK(off != 0);
        CHECK(off == 0 || (in(off, size) && size == sheet.size() && size == size_t(th) * 128 &&
                           std::memcmp(b.data() + off, sheet.data(), sheet.size()) == 0));
        CHECK(!fb(vx, vy, 64, th) && vx + 64 <= 1024 && vy + th <= 464);
    }
    // The canvas descriptor follows the font descriptors with no gap.
    const size_t cv = table + fontCount * 112;
    const size_t elems = size_t(rd32(b, cv)), nameLen = uint8_t(b[cv + 4]), count = uint8_t(b[cv + 6]);
    const size_t nameOff = size_t(rd32(b, cv + 8));
    CHECK(nameLen == 7 && count == 4 && in(elems, count * 48) && (uint8_t(b[cv + 7]) & 1) && nameOff + 8 <= b.size() &&
          b.compare(nameOff, 8, std::string("Loading\0", 8)) == 0);
    if (!in(elems, count * 48)) return;
    auto nameOf = [&](size_t e) {
        const size_t off = size_t(rd32(b, e + 4)), len = uint8_t(b[e + 2]);
        return off + len < b.size() ? b.substr(off, len) : std::string();
    };
    int found = 0;
    for (size_t k = 0; k < count; k++) {
        const size_t e = elems + 48 * k;
        const std::string name = nameOf(e);
        if (name == "loading") {
            found++;
            CHECK(uint8_t(b[e]) == 3);
            CHECK(rdi16(b, e + 8) == 40 && rdi16(b, e + 10) == 200 && rdi16(b, e + 12) == 240 && rdi16(b, e + 14) == 8);
        } else if (name == "title") {
            const size_t t = size_t(rd32(b, e + 40));
            CHECK(uint8_t(b[e]) == 2 && uint8_t(b[e + 24]) == 1 && uint8_t(b[e + 24]) <= fontCount);
            CHECK(t + 11 <= b.size() && b.compare(t, 11, std::string("Loading...\0", 11)) == 0);
        } else if (name == "logo") {
            // 4bpp: the texture page and CLUT the atlas and CLUT records give.
            CHECK(uint8_t(b[e]) == 0 && uint8_t(b[e + 34]) == 0);
            CHECK(uint8_t(b[e + 24]) == atlasX / 64 && uint8_t(b[e + 25]) == atlasY / 256 && atlasW > 0);
            CHECK(rd16(b, e + 26) == clutX && rd16(b, e + 28) == clutY);
        }
    }
    CHECK(found == 1);

    // The splashpack leaves the loading canvas (and its image) out: one
    // canvas fewer, and the same pack and .vram as a scene without it.
    splash::ExportResult sr = splash::exportSplashpack(scene, project, project / "with.splashpack");
    CHECK(sr.ok());
    CHECK(rd16(readAll(project / "with.splashpack"), 92) == scene.canvases.size() - 1);
    splash::Scene without = scene;
    without.canvases.pop_back();
    without.settings.loadingCanvas.clear();
    CHECK(splash::exportSplashpack(without, project, project / "without.splashpack").ok());
    CHECK(readAll(project / "with.vram") == readAll(project / "without.vram"));
    // Without a loading canvas every canvas stays in the pack.
    CHECK(splash::exportSplashpack(plain, project, project / "plain.splashpack").ok());
    CHECK(rd16(readAll(project / "plain.splashpack"), 92) == scene.canvases.size());

    // A name that matches no canvas is an error from both exports.
    splash::Scene missing = scene;
    missing.settings.loadingCanvas = "Nope";
    CHECK(hasError(splash::exportLoaderPack(missing, project, project / "nope.loading"), "'Nope'"));
    CHECK(hasError(splash::exportSplashpack(missing, project, project / "nope.splashpack"), "'Nope'"));
    CHECK(!fs::exists(project / "nope.loading"));

    // Play writes scene_0.loading with the pack, and removes it once unset.
    const fs::path dir = g_outDir / "loadingplay";
    fs::remove_all(dir);
    splash::ExportResult pr = editor::exportForPlay(scene, project, dir);
    CHECK(pr.ok() && readAll(dir / "scene_0.loading") == b);
    pr = editor::exportForPlay(plain, project, dir);
    CHECK(pr.ok() && fs::exists(dir / "scene_0.splashpack") && !fs::exists(dir / "scene_0.loading"));
}

TEST(UiCanvas, testUiMultiEdit) { testUiMultiEdit(); }
TEST(UiCanvas, testUiProblems) { testUiProblems(); }
TEST(UiCanvas, testUiRender) { testUiRender(); }
TEST(UiCanvas, testUiBlendSaveLoad) { testUiBlendSaveLoad(); }
TEST(UiCanvas, testUiTextAlign) { testUiTextAlign(); }
TEST(UiCanvas, testUiBlendExport) { testUiBlendExport(); }
TEST(UiCanvas, testUiBlendEdit) { testUiBlendEdit(); }
TEST(UiCanvas, testUiBlendRender) { testUiBlendRender(); }
TEST(UiCanvas, testUiMatchesRuntime) { testUiMatchesRuntime(); }
TEST(UiCanvas, testLoaderPack) { testLoaderPack(); }
