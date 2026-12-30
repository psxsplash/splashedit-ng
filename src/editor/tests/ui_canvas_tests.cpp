#include "test_helpers.hh"

using namespace edtest;

void testUiLayout() {
    using namespace editor::uic;
    const Screen s;
    // tests/ui/ui.scene's anchored elements, where tests/cli/test_ui.py expects them.
    splash::UIElement bar = uiBox("bar", 0, -20, 0, 20);
    bar.anchorMin = {0, 1};
    bar.anchorMax = {1, 1};
    CHECK((layout(bar, s) == Rect{0, 220, 320, 20}));
    splash::UIElement corner = uiBox("corner", -8, 0, 8, 8);
    corner.anchorMin = corner.anchorMax = {1, 0};
    CHECK((layout(corner, s) == Rect{312, 0, 8, 8}));
    CHECK((layout(uiBox("hp", 8, 80, 120, 10), s) == Rect{8, 80, 120, 10}));
    // place() is layout()'s inverse, keeping the anchors.
    for (splash::UIElement e : {bar, corner}) {
        const auto amin = e.anchorMin, amax = e.anchorMax;
        place(e, Rect{10, 30, 50, 12}, s);
        CHECK((layout(e, s) == Rect{10, 30, 50, 12}));
        CHECK(e.anchorMin == amin && e.anchorMax == amax);
    }
    // Centre anchor at an odd resolution: the export rounds 160.5 and 120.5 to even.
    splash::UIElement mid = uiBox("mid", -10, -5, 20, 10);
    mid.anchorMin = mid.anchorMax = {0.5f, 0.5f};
    CHECK((layout(mid, Screen{321, 241}) == Rect{150, 115, 20, 10}));
    // What the runtime draws: a left overhang shrinks it, the right edge cuts it.
    CHECK((drawn(uiBox("l", -8, 4, 20, 10), s) == Rect{0, 4, 12, 10}));
    CHECK((drawn(uiBox("r", 310, 235, 20, 10), s) == Rect{310, 235, 10, 5}));
    CHECK((drawn(uiBox("gone", -30, 0, 20, 10), s) == Rect{0, 0, 1, 10}));
    // A line's layout is its endpoints' box; place() moves both endpoints.
    splash::UIElement line = uiScene().canvases[0].elements[3];
    CHECK((layout(line, s) == Rect{200, 100, 101, 101}));
    place(line, Rect{0, 0, 5, 5}, s);
    CHECK((line.from == std::array<int, 2>{0, 0} && line.to == std::array<int, 2>{100, 100}));
}

void testUiHitTest() {
    using namespace editor::uic;
    using H = Handle;
    const Screen s;
    const splash::UICanvas cv = uiScene().canvases[0];
    CHECK(hitTest(cv, s, 10, 10) == 0);  // only the back box
    CHECK(hitTest(cv, s, 60, 30) == 1);  // both: the front one wins
    CHECK(hitTest(cv, s, 99.5f, 49.5f) == 1);
    CHECK(hitTest(cv, s, 160, 30) == -1);        // only the hidden box: hidden ones do not count
    CHECK(hitTest(cv, s, 250.5f, 151.5f) == 3);  // on the line
    CHECK(hitTest(cv, s, 250, 160) == -1);       // 8 px off it
    CHECK(hitTest(cv, s, 250, 160, 10) == 3);    // within a wider slop
    CHECK(hitTest(cv, s, 150, 20) == -1);        // right edge is exclusive
    // Handles: corners first, then edges, inside moves.
    const Rect r{10, 10, 40, 20};
    CHECK(hitHandle(r, 10, 10, 2) == H::TopLeft);
    CHECK(hitHandle(r, 51, 31, 2) == H::BottomRight);
    CHECK(hitHandle(r, 49, 9, 2) == H::TopRight);
    CHECK(hitHandle(r, 11, 29, 2) == H::BottomLeft);
    CHECK(hitHandle(r, 30, 9, 2) == H::Top);
    CHECK(hitHandle(r, 30, 30, 2) == H::Bottom);
    CHECK(hitHandle(r, 9, 20, 2) == H::Left);
    CHECK(hitHandle(r, 50, 20, 2) == H::Right);
    CHECK(hitHandle(r, 30, 20, 2) == H::Move);
    CHECK(hitHandle(r, 70, 20, 2) == H::None);
    const splash::UIElement& line = cv.elements[3];
    CHECK(hitLineHandle(line, 200.5f, 100.5f, 3) == H::LineFrom);
    CHECK(hitLineHandle(line, 301, 201, 3) == H::LineTo);
    CHECK(hitLineHandle(line, 250.5f, 150.5f, 3) == H::Move);
    CHECK(hitLineHandle(line, 200, 150, 3) == H::None);
}

void testUiResize() {
    using namespace editor::uic;
    using H = Handle;
    const Rect r{10, 10, 40, 20};
    CHECK((resize(r, H::BottomRight, 5, 3) == Rect{10, 10, 45, 23}));
    CHECK((resize(r, H::TopLeft, 5, 3) == Rect{15, 13, 35, 17}));
    CHECK((resize(r, H::Right, 7, 99) == Rect{10, 10, 47, 20}));  // an edge moves on its own axis only
    CHECK((resize(r, H::Top, 99, -4) == Rect{10, 6, 40, 24}));
    // Dragged past the opposite edge: stops 1 px short, the opposite edge stays put.
    CHECK((resize(r, H::Left, 100, 0) == Rect{49, 10, 1, 20}));
    CHECK((resize(r, H::BottomRight, -100, -100) == Rect{10, 10, 1, 1}));
    CHECK((resize(r, H::TopRight, -100, 100) == Rect{10, 29, 1, 1}));
    // Within the format's 16-bit sizes.
    CHECK(resize(r, H::Right, 100000, 0).w == 32767);
    CHECK(resize(r, H::Left, -100000, 0).right() == r.right());
    CHECK(resize(r, H::Move, 5, 5) == r);
}

void testUiSnap() {
    using namespace editor::uic;
    const Screen s;
    const splash::UICanvas cv = uiScene().canvases[0];
    // Near the screen's left edge: snaps to it, with a full-height guide.
    Snapped a = snapMove(cv, 1, Rect{2, 120, 30, 10}, s, 3);
    CHECK((a.rect == Rect{0, 120, 30, 10}));
    CHECK(std::count(a.guides.begin(), a.guides.end(), Guide{true, 0, 0, 240}) == 1);
    // Centre on the screen's centre.
    Snapped b = snapMove(cv, 1, Rect{146, 300, 30, 10}, s, 3);
    CHECK(b.rect.x == 145 && b.rect.y == 300);
    CHECK(std::count(b.guides.begin(), b.guides.end(), Guide{true, 160, 0, 240}) == 1);
    // To another element's edge (the back box ends at x 100), the guide spanning both.
    Snapped c = snapMove(cv, 1, Rect{102, 60, 10, 10}, s, 3);
    CHECK(c.rect.x == 100);
    CHECK(std::count(c.guides.begin(), c.guides.end(), Guide{true, 100, 0, 70}) == 1);
    // Out of reach: unchanged, no guides.
    Snapped d = snapMove(cv, 1, Rect{110, 60, 10, 10}, s, 3);
    CHECK((d.rect == Rect{110, 60, 10, 10}) && d.guides.empty());
    // Hidden elements are no targets (the hidden box ends at 200), itself neither.
    CHECK(snapMove(cv, 1, Rect{203, 60, 10, 10}, s, 2).rect.x == 203);
    CHECK(snapMove(cv, 0, Rect{1, 60, 10, 10}, s, 0).rect.x == 1);
    // Both axes at once: bottom edge to the screen's bottom.
    Snapped e = snapMove(cv, 1, Rect{318, 228, 1, 10}, s, 3);
    CHECK(e.rect.x == 319 && e.rect.y == 230 && e.guides.size() == 2);
    // Resize: only the moving edge snaps, the opposite one stays.
    Snapped f = snapResize(cv, 1, Rect{50, 20, 52, 50}, Handle::Right, s, 3);
    CHECK((f.rect == Rect{50, 20, 50, 50}) && f.guides.size() == 1);
    Snapped g = snapResize(cv, 1, Rect{2, 20, 98, 50}, Handle::Left, s, 3);
    CHECK((g.rect == Rect{0, 20, 100, 50}));
    Snapped h = snapResize(cv, 1, Rect{2, 20, 98, 50}, Handle::Right, s, 3);  // the left edge does not
    CHECK((h.rect == Rect{2, 20, 98, 50}));
    // A line endpoint.
    int x = 158, y = 49;
    std::vector<Guide> pg = snapPoint(cv, 3, &x, &y, s, 3);
    CHECK(x == 160 && y == 50 && pg.size() == 2);
}

void testUiZOrder() {
    using namespace editor::uic;
    editor::Document d;
    d.reset(uiScene());
    auto names = [&](int c) {
        std::string out;
        for (const auto& e : d.scene().canvases[size_t(c)].elements) out += e.name + ",";
        return out;
    };
    d.selectUi({0, 0});
    CHECK(moveElement(d, 0, 0, 2));
    CHECK(names(0) == "front,hidden,back,line,");
    CHECK((d.uiSelection() == editor::Document::UiSelection{0, 2}));  // follows the element
    // Another element moving past the selected one shifts it.
    CHECK(moveElement(d, 0, 3, 0));
    CHECK(names(0) == "line,front,hidden,back,");
    CHECK(d.uiSelection().element == 3);
    // Clamped to the list; a move to where it is does nothing.
    CHECK(moveElement(d, 0, 1, 99) && names(0) == "line,hidden,back,front,");
    CHECK(!moveElement(d, 0, 3, 3) && !moveElement(d, 0, 9, 0) && !moveElement(d, 5, 0, 1));
    CHECK(d.historySize() == 3);
    // One undo per move, selection and order back.
    CHECK(d.undo() && names(0) == "line,front,hidden,back,");
    CHECK(d.undo() && d.undo() && names(0) == "back,front,hidden,line,");
    CHECK((d.uiSelection() == editor::Document::UiSelection{0, 0}));
    CHECK(names(1) == "panel,");
}

void testUiUndo() {
    using namespace editor::uic;
    const Screen s;
    editor::Document d;
    d.reset(uiScene());
    d.selectUi({0, 1});
    // A drag: many edits under one key, one undo step.
    for (int i = 1; i <= 10; i++)
        editElement(d, 0, 1, [&](splash::UIElement& e) { place(e, Rect{50 + i, 20 + i, 100, 50}, s); }, "drag");
    d.endMerge();
    CHECK((layout(d.scene().canvases[0].elements[1], s) == Rect{60, 30, 100, 50}));
    CHECK(d.historySize() == 1 && d.dirty());
    // A no-op edit pushes nothing.
    CHECK(!editElement(d, 0, 1, [](splash::UIElement&) {}));
    CHECK(d.historySize() == 1);
    // The next drag is its own step.
    editElement(d, 0, 1, [&](splash::UIElement& e) { e.rect[2] = 7; }, "drag");
    d.endMerge();
    CHECK(d.historySize() == 2);
    CHECK(d.undo() && d.scene().canvases[0].elements[1].rect[2] == 100);
    CHECK(d.undo() && (layout(d.scene().canvases[0].elements[1], s) == Rect{50, 20, 100, 50}));
    CHECK(!d.dirty());
    CHECK(d.redo() && d.scene().canvases[0].elements[1].rect[0] == 60);
    // Add, duplicate, delete: each one step, each selecting what it made.
    d.reset(uiScene());
    int added = addElement(d, 1, splash::UIElementType::Text, s);
    CHECK(added == 1 && d.scene().canvases[1].elements[1].name == "Text");
    CHECK((d.uiSelection() == editor::Document::UiSelection{1, 1}));
    CHECK((layout(d.scene().canvases[1].elements[1], s) == Rect{100, 112, 120, 16}));
    CHECK(addElement(d, 1, splash::UIElementType::Text, s) == 2 &&
          d.scene().canvases[1].elements[2].name == "Text (2)");
    int dup = duplicateElement(d, 0, 0);
    CHECK(dup == 1 && d.scene().canvases[0].elements[1].name == "back (2)");
    CHECK((layout(d.scene().canvases[0].elements[1], s) == Rect{0, 0, 100, 50}));
    CHECK(duplicateElement(d, 0, 1) == 2 && d.scene().canvases[0].elements[2].name == "back (3)");
    CHECK(deleteElement(d, 0, 0) && d.scene().canvases[0].elements[0].name == "back (2)");
    CHECK((d.uiSelection() == editor::Document::UiSelection{0, -1}));
    CHECK(d.historySize() == 5);
    CHECK(d.undo() && d.scene().canvases[0].elements[0].name == "back");
    CHECK((d.uiSelection() == editor::Document::UiSelection{0, 2}));  // the selection from before the delete
    CHECK(d.undo() && d.undo() && d.scene().canvases[0].elements.size() == 4);
    CHECK(d.undo() && d.undo() && d.scene().canvases[1].elements.size() == 1);
    // Canvases.
    int c = addCanvas(d);
    CHECK(c == 2 && d.scene().canvases[2].name == "Canvas" &&
          (d.uiSelection() == editor::Document::UiSelection{2, -1}));
    CHECK(addCanvas(d) == 3 && d.scene().canvases[3].name == "Canvas (2)");
    CHECK(editCanvas(d, 0, [](splash::UICanvas& cv) { cv.visible = false; }) && !d.scene().canvases[0].visible);
    CHECK(deleteCanvas(d, 3) && d.scene().canvases.size() == 3 && d.uiSelection().canvas == 2);
    CHECK(d.undo() && d.undo() && d.scene().canvases[0].visible && d.scene().canvases.size() == 4);
    // Undo and save: the file holds what the document shows.
    d.reset(uiScene(), g_outDir, "uicanvas");
    std::filesystem::create_directories(g_outDir);
    CHECK(d.saveAs("uicanvas.scene") == std::nullopt);
    editElement(d, 0, 0, [&](splash::UIElement& e) { place(e, Rect{5, 6, 7, 8}, s); });
    CHECK(d.save() == std::nullopt);
    splash::Scene back = splash::loadScene(g_outDir / "uicanvas.scene");
    CHECK((layout(back.canvases[0].elements[0], s) == Rect{5, 6, 7, 8}));
}

// The scene's loading canvas follows a rename of that canvas in the same undo
// step; renaming another canvas or deleting it leaves the name alone.
void testUiLoadingRename() {
    using namespace editor::uic;
    editor::Document d;
    splash::Scene sc = uiScene();
    sc.settings.loadingCanvas = "menu";
    d.reset(sc);
    CHECK(editCanvas(d, 1, [](splash::UICanvas& cv) { cv.name = "Loading"; }));
    CHECK(d.scene().settings.loadingCanvas == "Loading" && d.historySize() == 1);
    CHECK(d.undo() && d.scene().canvases[1].name == "menu" && d.scene().settings.loadingCanvas == "menu");
    CHECK(d.redo() && d.scene().settings.loadingCanvas == "Loading");
    CHECK(editCanvas(d, 0, [](splash::UICanvas& cv) { cv.name = "hud2"; }) &&
          d.scene().settings.loadingCanvas == "Loading");
    CHECK(editCanvas(d, 1, [](splash::UICanvas& cv) { cv.visible = false; }) &&
          d.scene().settings.loadingCanvas == "Loading");
    CHECK(deleteCanvas(d, 1) && d.scene().canvases.size() == 1 && d.scene().settings.loadingCanvas == "Loading");
    CHECK(d.undo() && d.scene().canvases.size() == 2 && d.scene().settings.loadingCanvas == "Loading");
    // A setting changed after a UI edit comes back on undo, the UI edit's own name with it.
    d.editSettings([](splash::SceneSettings& st) { st.loadingCanvas = "hud2"; });
    CHECK(editCanvas(d, 0, [](splash::UICanvas& cv) { cv.name = "HUD"; }) && d.scene().settings.loadingCanvas == "HUD");
    CHECK(d.undo() && d.scene().settings.loadingCanvas == "hud2");
    CHECK(d.undo() && d.scene().settings.loadingCanvas == "Loading");
    // No loading canvas: a rename sets none.
    d.reset(uiScene());
    CHECK(editCanvas(d, 0, [](splash::UICanvas& cv) { cv.name = "x"; }) && d.scene().settings.loadingCanvas.empty());
}

// The Scene fonts: add (numbered names, at most three), edit, rename (every
// text element that uses the font follows, refusals), delete (its text
// elements go back to the system font), each one undo step that carries the
// fonts and the canvases together; and the rendered sheets follow the edits.
void testUiFonts() {
    using namespace editor::uic;
    editor::Document d;
    splash::Scene sc = uiScene();
    splash::UIElement t0 = uiBox("t0", 0, 0, 50, 16), t1 = uiBox("t1", 0, 20, 50, 16);
    t0.type = t1.type = splash::UIElementType::Text;
    t0.text = t1.text = "Hi";
    t0.font = t1.font = "font";
    sc.canvases[0].elements.push_back(t0);
    sc.canvases[1].elements.push_back(t1);
    d.reset(sc);
    CHECK(addFont(d, "fonts/a.ttf") == 0 && d.scene().fonts[0].name == "font" &&
          d.scene().fonts[0].source == "fonts/a.ttf");
    CHECK(addFont(d, "fonts/b.png") == 1 && d.scene().fonts[1].name == "font (2)" &&
          d.scene().fonts[1].bitmap == "fonts/b.png" && d.scene().fonts[1].source.empty());
    CHECK(addFont(d, "") == 2 && d.scene().fonts[2].name == "font (3)" && d.scene().fonts[2].source.empty());
    CHECK(d.historySize() == 3);
    CHECK(addFont(d, "fonts/a.ttf") == -1 && d.scene().fonts.size() == 3 && d.historySize() == 3);
    CHECK(d.undo() && d.scene().fonts.size() == 2 && d.redo() && d.scene().fonts.size() == 3);
    // Edits: the name stays; one merge key is one step.
    CHECK(editFont(
              d, 0,
              [](splash::UIFont& f) {
                  f.size = 20;
                  f.name = "sneaky";
              },
              "k") &&
          d.scene().fonts[0].name == "font");
    CHECK(editFont(
              d, 0, [](splash::UIFont& f) { f.size = 24; }, "k") &&
          d.scene().fonts[0].size == 24 && d.historySize() == 4);
    d.endMerge();
    CHECK(!editFont(d, 0, [](splash::UIFont& f) { f.size = 24; }) && !editFont(d, 7, [](splash::UIFont&) {}));
    setFontFile(d.sceneMut().fonts[2], "x.ttf");
    CHECK(d.scene().fonts[2].source == "x.ttf" && d.scene().fonts[2].bitmap.empty());
    // Rename: both canvases' text elements follow, in the same step.
    CHECK(renameFont(d, 0, "title") && d.scene().fonts[0].name == "title");
    CHECK(d.scene().canvases[0].elements.back().font == "title" &&
          d.scene().canvases[1].elements.back().font == "title");
    CHECK(d.historySize() == 5);
    CHECK(d.undo() && d.scene().fonts[0].name == "font" && d.scene().canvases[0].elements.back().font == "font" &&
          d.scene().canvases[1].elements.back().font == "font");
    CHECK(d.redo() && d.scene().canvases[1].elements.back().font == "title");
    // Refused: a name another font has, an empty one; nothing changes.
    std::string why;
    CHECK(!renameFont(d, 1, "title", &why) && why.find("already") != std::string::npos &&
          d.scene().fonts[1].name == "font (2)");
    why.clear();
    CHECK(!renameFont(d, 1, "", &why) && !why.empty() && d.historySize() == 5);
    CHECK(!renameFont(d, 0, "title", &why));  // unchanged: no step
    CHECK(uniqueFontName(d.scene().fonts, "font (2)") == "font (4)" && fontUses(d.scene(), "title") == 2);
    // Delete: the text elements that used it go back to the system font.
    CHECK(deleteFont(d, 0) && d.scene().fonts.size() == 2 && d.scene().fonts[0].name == "font (2)");
    CHECK(d.scene().canvases[0].elements.back().font.empty() && d.scene().canvases[1].elements.back().font.empty());
    CHECK(d.undo() && d.scene().fonts.size() == 3 && d.scene().fonts[0].name == "title" &&
          d.scene().canvases[0].elements.back().font == "title" &&
          d.scene().canvases[1].elements.back().font == "title");
    CHECK(!deleteFont(d, 5));
    // Undo puts the selection back too, and a UI element edit keeps the fonts.
    CHECK(editElement(d, 0, 0, [](splash::UIElement& e) { e.name = "b2"; }) && d.scene().fonts.size() == 3);
    CHECK(d.undo() && d.scene().fonts.size() == 3 && d.scene().fonts[0].name == "title");

    // The sheets: a rename, an edit and a delete-then-add under the same name show the new font.
    const std::filesystem::path src = SPLASHEDIT_SOURCE_DIR;
    const std::filesystem::path project = g_outDir / "uifonts";
    std::filesystem::remove_all(project);
    std::filesystem::create_directories(project);
    std::filesystem::copy_file(src / "assets" / "fonts" / "Inter-Regular.ttf", project / "inter.ttf");
    editor::Document e;
    splash::Scene es = uiScene();
    es.canvases[0].elements.push_back(t0);
    e.reset(es);
    Assets assets;
    assets.refresh(project, 0);
    CHECK(addFont(e, "inter.ttf") == 0);
    CHECK(editFont(e, 0, [](splash::UIFont& f) { f.size = 12; }));
    const splash::FontSheet* a = assets.font(e.scene(), "font");
    CHECK(a != nullptr);
    const int h12 = a ? a->glyphHeight : 0;
    CHECK(editFont(e, 0, [](splash::UIFont& f) { f.size = 32; }));
    const splash::FontSheet* b = assets.font(e.scene(), "font");
    CHECK(b && b->glyphHeight > h12);
    CHECK(renameFont(e, 0, "big") && assets.font(e.scene(), "font") == nullptr &&
          assets.font(e.scene(), "big") != nullptr);
    CHECK(e.scene().canvases[0].elements.back().font == "big");
    CHECK(deleteFont(e, 0) && addFont(e, "inter.ttf") == 0 && renameFont(e, 0, "big"));
    const splash::FontSheet* c = assets.font(e.scene(), "big");
    CHECK(c && e.scene().fonts[0].size == 16);
    CHECK(c && b && c->glyphHeight < 32 && c->glyphHeight != b->glyphHeight);
    std::string err;
    CHECK(editFont(e, 0, [](splash::UIFont& f) { f.source = "missing.ttf"; }) && !assets.font(e.scene(), "big", &err) &&
          !err.empty());
    // The sample line: drawn by render(), as wide as the text, some of it lit.
    CHECK(editFont(e, 0, [](splash::UIFont& f) { f.source = "inter.ttf"; }));
    Screen size;
    std::vector<uint32_t> px = renderSample(e.scene(), assets, "big", "AaBb", 0, &size);
    CHECK(size.w == textWidth(e.scene(), assets, "big", "AaBb") && size.w > 8 &&
          px.size() == size_t(size.w) * size_t(size.h));
    CHECK(std::count(px.begin(), px.end(), 0xffffffffu) > 10);
}

// Bitmap font spacing (#310): without explicit advances, each character
// advances by its ink plus `gap` columns, or by a full cell when monospace;
// advances given in the scene win over both. The scene file keeps the two
// only when they differ from the defaults, and the editor's sheet cache
// rebuilds when either changes.
void testUiFontSpacing() {
    namespace fs = std::filesystem;
    const fs::path dir = g_outDir / "fontspacing";
    fs::remove_all(dir);
    fs::create_directories(dir);
    // 8x8 cells, 32 a row: glyph i inks columns 0..i%7 of its third row,
    // except 0 (space) and 5, which are empty.
    auto inked = [](int i) { return i != 0 && i != 5; };
    splash::Image img;
    img.width = 256, img.height = 24;
    img.pixels.assign(size_t(256) * 24, splash::Image::Px{0, 0, 0, 0});
    for (int i = 0; i < 95; i++)
        if (inked(i))
            for (int x = 0; x <= i % 7; x++) {
                const int px = (i % 32) * 8 + x, py = (i / 32) * 8 + 2;
                img.pixels[size_t(23 - py) * 256 + px] = splash::Image::Px{1, 1, 1, 1};  // rows are bottom-up
            }
    splash::savePng(img, dir / "font.png");
    splash::UIFont uf;
    uf.name = "bm";
    uf.bitmap = "font.png";
    uf.glyphWidth = 8;
    uf.glyphHeight = 8;
    CHECK(!uf.monospace && uf.gap == 1);
    auto advances = [&](const splash::UIFont& f) { return splash::buildFont(f, dir).advances; };
    // Gap 1, the default: the measurement as it was, ink plus one, empty half a cell.
    const std::array<uint8_t, 96> one = advances(uf);
    bool same = true;
    for (int i = 0; i < 95; i++) same = same && one[size_t(i)] == (inked(i) ? i % 7 + 2 : 4);
    CHECK(same && one[95] == 8);
    // Gap 0: each inked character one narrower; gap 3: two wider. Empty cells and 0x7F keep theirs.
    splash::UIFont g0 = uf, g3 = uf;
    g0.gap = 0;
    g3.gap = 3;
    const std::array<uint8_t, 96> zero = advances(g0), three = advances(g3);
    bool less = true, more = true;
    for (int i = 0; i < 95; i++) {
        less = less && zero[size_t(i)] == (inked(i) ? one[size_t(i)] - 1 : one[size_t(i)]);
        more = more && three[size_t(i)] == (inked(i) ? one[size_t(i)] + 2 : one[size_t(i)]);
    }
    CHECK(less && zero[95] == 8);
    CHECK(more && three[95] == 8);
    // Monospace: every advance the cell width, whatever the gap.
    splash::UIFont mono = g3;
    mono.monospace = true;
    const std::array<uint8_t, 96> m = advances(mono);
    CHECK(std::all_of(m.begin(), m.end(), [](uint8_t a) { return a == 8; }));
    // Explicit advances override both.
    splash::UIFont given = mono;
    given.gap = 0;
    given.advances.assign(96, 5);
    const std::array<uint8_t, 96> gv = advances(given);
    CHECK(std::all_of(gv.begin(), gv.end(), [](uint8_t a) { return a == 5; }));
    given.monospace = false;
    CHECK(advances(given) == gv);

    // The scene file: defaults left out, others kept and read back.
    auto slurp = [](const fs::path& f) { return fileBytes(f); };
    splash::Scene sc;
    sc.fonts.push_back(uf);
    splash::saveScene(sc, dir / "plain.scene");
    const std::string plain = slurp(dir / "plain.scene");
    CHECK(plain.find("monospace") == std::string::npos && plain.find("\"gap\"") == std::string::npos);
    const splash::Scene pb = splash::loadScene(dir / "plain.scene");
    CHECK(pb.fonts.size() == 1 && !pb.fonts[0].monospace && pb.fonts[0].gap == 1 && pb.fonts[0].extra.empty());
    splash::saveScene(pb, dir / "plain2.scene");
    CHECK(slurp(dir / "plain2.scene") == plain);
    sc.fonts[0].monospace = true;
    sc.fonts[0].gap = 0;
    splash::saveScene(sc, dir / "set.scene");
    const std::string set = slurp(dir / "set.scene");
    CHECK(set.find("\"monospace\": true") != std::string::npos && set.find("\"gap\": 0") != std::string::npos);
    const splash::Scene sb = splash::loadScene(dir / "set.scene");
    CHECK(sb.fonts.size() == 1 && sb.fonts[0].monospace && sb.fonts[0].gap == 0 && sb.fonts[0].extra.empty());
    sc.fonts[0].monospace = false;
    sc.fonts[0].gap = 16;
    splash::saveScene(sc, dir / "wide.scene");
    CHECK(splash::loadScene(dir / "wide.scene").fonts[0].gap == 16);
    // A gap outside 0..16 is refused.
    {
        std::string text = slurp(dir / "wide.scene");
        const size_t at = text.find("\"gap\": 16");
        CHECK(at != std::string::npos);
        if (at != std::string::npos) text.replace(at, std::strlen("\"gap\": 16"), "\"gap\": 17");
        std::ofstream(dir / "bad.scene", std::ios::binary) << text;
        std::string why;
        try {
            splash::loadScene(dir / "bad.scene");
        } catch (const std::exception& e) {
            why = e.what();
        }
        CHECK(why.find("gap must be 0..16") != std::string::npos);
    }

    // The editor's sheet follows a change to either.
    editor::uic::Assets assets;
    assets.refresh(dir, 0);
    splash::Scene es;
    es.fonts.push_back(uf);
    const splash::FontSheet* a = assets.font(es, "bm");
    CHECK(a && a->advances == one);
    es.fonts[0].gap = 3;
    a = assets.font(es, "bm");
    CHECK(a && a->advances == three);
    es.fonts[0].monospace = true;
    a = assets.font(es, "bm");
    CHECK(a && a->advances == m);
}

// A canvas's default font (PSXCanvas.defaultFont): the scene file keeps it
// (null for the system font, never in the extras); a text element without a
// font of its own resolves to it; font rename and delete rewrite it in the
// same undo step as the elements; the preview draws with it; a default font
// the scene does not have is a canvas problem.
void testUiCanvasDefaultFont() {
    using namespace editor::uic;
    namespace fs = std::filesystem;
    // Scene file round trip.
    const fs::path dir = g_outDir / "cvfont";
    fs::remove_all(dir);
    fs::create_directories(dir);
    splash::Scene rt = uiScene();
    rt.canvases[0].defaultFont = "font (2)";
    splash::saveScene(rt, dir / "rt.scene");
    std::string text;
    {
        std::ifstream in(dir / "rt.scene", std::ios::binary);
        text.assign((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    }
    CHECK(text.find("\"defaultFont\": \"font (2)\"") != std::string::npos);
    CHECK(text.find("\"defaultFont\": null") != std::string::npos);  // the second canvas: the system font
    const splash::Scene back = splash::loadScene(dir / "rt.scene");
    CHECK(back.canvases.size() == 2 && back.canvases[0].defaultFont == "font (2)" &&
          back.canvases[1].defaultFont.empty());
    CHECK(back.canvases[0].extra.empty() && back.canvases[1].extra.empty());
    // An unknown key still goes to the extras, and back out.
    {
        std::string withExtra = text;
        const size_t at = withExtra.find("\"defaultFont\": \"font (2)\"");
        withExtra.insert(at, "\"futureKey\": 7, ");
        std::ofstream(dir / "extra.scene", std::ios::binary) << withExtra;
        const splash::Scene ex = splash::loadScene(dir / "extra.scene");
        CHECK(ex.canvases[0].defaultFont == "font (2)" && ex.canvases[0].extra.size() == 1 &&
              ex.canvases[0].extra[0].first == "futureKey");
    }

    // The resolver.
    splash::UICanvas cv;
    splash::UIElement el;
    el.type = splash::UIElementType::Text;
    CHECK(splash::effectiveFont(cv, el).empty());
    cv.defaultFont = "font (2)";
    CHECK(splash::effectiveFont(cv, el) == "font (2)");
    el.font = "font";
    CHECK(splash::effectiveFont(cv, el) == "font");

    // Rename and delete.
    editor::Document d;
    splash::Scene sc = uiScene();
    splash::UIElement t0 = uiBox("t0", 0, 0, 50, 16);
    t0.type = splash::UIElementType::Text;
    t0.text = "Hi";
    sc.canvases[0].elements.push_back(t0);
    d.reset(sc);
    CHECK(addFont(d, "fonts/a.ttf") == 0 && addFont(d, "fonts/b.ttf") == 1 && d.scene().fonts[1].name == "font (2)");
    CHECK(editCanvas(d, 0, [](splash::UICanvas& c) { c.defaultFont = "font (2)"; }) &&
          d.scene().canvases[0].defaultFont == "font (2)");
    const size_t h0 = d.historySize();
    CHECK(fontUses(d.scene(), "font (2)") == 1 && fontUses(d.scene(), "font") == 0);
    CHECK(d.undo() && d.scene().canvases[0].defaultFont.empty() && d.redo() &&
          d.scene().canvases[0].defaultFont == "font (2)");
    CHECK(renameFont(d, 1, "body") && d.scene().canvases[0].defaultFont == "body" &&
          d.scene().canvases[1].defaultFont.empty());
    CHECK(d.historySize() == h0 + 1);
    CHECK(d.undo() && d.scene().canvases[0].defaultFont == "font (2)" && d.scene().fonts[1].name == "font (2)");
    CHECK(d.redo() && d.scene().canvases[0].defaultFont == "body");
    CHECK(canvasProblems(d, 0).empty());
    CHECK(deleteFont(d, 1) && d.scene().canvases[0].defaultFont.empty() && d.historySize() == h0 + 2);
    CHECK(d.undo() && d.scene().canvases[0].defaultFont == "body" && d.scene().fonts.size() == 2);
    // A default font the scene does not have: the canvas says so.
    CHECK(editCanvas(d, 0, [](splash::UICanvas& c) { c.defaultFont = "gone"; }));
    bool reported = false;
    for (const Problem& p : canvasProblems(d, 0))
        reported |= p.title == "No such default font" && p.body.find("'gone'") != std::string::npos;
    CHECK(reported);
    CHECK(canvasProblems(d, 1).empty());

    // The preview draws a fontless text element with its canvas's default.
    const fs::path src = SPLASHEDIT_SOURCE_DIR;
    fs::copy_file(src / "assets" / "fonts" / "Inter-Regular.ttf", dir / "inter.ttf");
    Assets assets;
    assets.refresh(dir, 0);
    splash::Scene ps;
    splash::UIFont uf;
    uf.name = "inter";
    uf.source = "inter.ttf";
    uf.size = 16;
    ps.fonts.push_back(uf);
    splash::UICanvas pc;
    pc.name = "p";
    splash::UIElement pt = uiBox("t", 0, 0, 200, 20);
    pt.type = splash::UIElementType::Text;
    pt.text = "Hello Wq";
    pt.color = {1, 1, 1};
    pc.elements.push_back(pt);
    ps.canvases.push_back(pc);
    Screen s;
    const std::vector<uint32_t> sys = render(ps, {true}, s, assets, 0);
    ps.canvases[0].defaultFont = "inter";
    const std::vector<uint32_t> viaDefault = render(ps, {true}, s, assets, 0);
    ps.canvases[0].defaultFont.clear();
    ps.canvases[0].elements[0].font = "inter";
    const std::vector<uint32_t> own = render(ps, {true}, s, assets, 0);
    CHECK(sys != own);  // the control: the font draws differently from the system font
    CHECK(viaDefault == own);
}

// Copy, cut and paste of UI elements: the clipboard text, the offset, the
// names, one undo step each, and text of the other kind refused both ways.
void testUiClipboard() {
    using namespace editor::uic;
    const Screen s;
    editor::Document d;
    d.reset(uiScene());
    const std::string text = copyElementText(d, 0, 1);
    CHECK(!text.empty() && text.find("splashedit-ui-elements") != std::string::npos);
    CHECK(copyElementText(d, 0, 9).empty() && copyElementText(d, 5, 0).empty());
    CHECK(d.historySize() == 0);
    // Pasted in front of the selection, 8 px down and right, renamed.
    int p = pasteElements(d, 0, 1, text, s);
    CHECK(p == 2 && d.scene().canvases[0].elements[2].name == "front (2)");
    CHECK((layout(d.scene().canvases[0].elements[2], s) == Rect{58, 28, 100, 50}));
    CHECK((d.uiSelection() == editor::Document::UiSelection{0, 2}));
    CHECK(d.historySize() == 1);
    // Again: past the first copy, not on it.
    CHECK(pasteElements(d, 0, 2, text, s) == 3 && d.scene().canvases[0].elements[3].name == "front (3)");
    CHECK((layout(d.scene().canvases[0].elements[3], s) == Rect{66, 36, 100, 50}));
    // One undo takes back one paste.
    CHECK(d.undo() && d.scene().canvases[0].elements.size() == 5 &&
          d.scene().canvases[0].elements[2].name == "front (2)");
    CHECK(d.undo() && d.scene().canvases[0].elements.size() == 4);
    // Cut (copy, then delete) and paste: back where it was, under its own name.
    const std::string cut = copyElementText(d, 0, 0);
    CHECK(deleteElement(d, 0, 0));
    CHECK(pasteElements(d, 0, -1, cut, s) == 3);
    const splash::UIElement& back = d.scene().canvases[0].elements[3];
    CHECK(back.name == "back" && (layout(back, s) == Rect{0, 0, 100, 50}));
    // Into another canvas, on top; a line moves by its endpoints.
    CHECK(pasteElements(d, 1, -1, copyElementText(d, 0, 2), s) == 1);
    const splash::UIElement& line = d.scene().canvases[1].elements[1];
    CHECK(line.type == splash::UIElementType::Line && line.name == "line" && line.from[0] == 200 && line.to[1] == 200);
    CHECK(pasteElements(d, 1, -1, copyElementText(d, 0, 2), s) == 2);
    CHECK(d.scene().canvases[1].elements[2].from[0] == 208 && d.scene().canvases[1].elements[2].to[1] == 208);
    // A group pasted where nothing sits keeps its layout, stacked elements
    // included (#339); pasted again onto itself, it steps as one.
    {
        std::vector<splash::UIElement> group(3);
        for (size_t k = 0; k < group.size(); k++) {
            group[k].type = splash::UIElementType::Box;
            group[k].name = "stack" + std::to_string(k);
            group[k].rect = {333, 77, 40, 40};
        }
        group[2].rect = {353, 77, 40, 40};
        const std::string stack = splash::writeUIElementsText(group);
        const size_t before = d.scene().canvases[1].elements.size();
        CHECK(pasteElements(d, 1, -1, stack, s) == int(before) + 2);
        const auto& els = d.scene().canvases[1].elements;
        CHECK((layout(els[before], s) == Rect{333, 77, 40, 40}));
        CHECK((layout(els[before + 1], s) == Rect{333, 77, 40, 40}));
        CHECK((layout(els[before + 2], s) == Rect{353, 77, 40, 40}));
        CHECK(pasteElements(d, 1, -1, stack, s) == int(before) + 5);
        const auto& again = d.scene().canvases[1].elements;
        CHECK((layout(again[before + 3], s) == Rect{341, 85, 40, 40}));
        CHECK((layout(again[before + 4], s) == Rect{341, 85, 40, 40}));
        CHECK((layout(again[before + 5], s) == Rect{361, 85, 40, 40}));
    }
    // Anchored elements keep their anchors and move on screen.
    d.reset(uiScene());
    editElement(d, 0, 0, [](splash::UIElement& e) {
        e.anchorMin = e.anchorMax = {1, 1};
        e.rect = {-110, -60, 100, 50};
    });
    CHECK(pasteElements(d, 0, 0, copyElementText(d, 0, 0), s) == 1);
    const splash::UIElement& anch = d.scene().canvases[0].elements[1];
    CHECK(anch.anchorMin[0] == 1 && (layout(anch, s) == Rect{s.w - 102, s.h - 52, 100, 50}));
    // Not ours: no change, no history.
    const size_t steps = d.historySize();
    CHECK(pasteElements(d, 0, -1, "hello", s) == -1);
    CHECK(pasteElements(d, 0, -1, "{\"splashedit-ui-elements\": 2, \"elements\": [{\"type\": \"box\"}]}", s) == -1);
    CHECK(pasteElements(d, 0, -1, "{\"splashedit-ui-elements\": 1, \"elements\": []}", s) == -1);
    CHECK(pasteElements(d, 7, -1, text, s) == -1);
    // Object clipboard text is not UI elements, and UI element text is not objects.
    editor::Document objs;
    splash::Scene withObj;
    withObj.objects.emplace_back();
    withObj.objects.back().name = "Crate";
    objs.reset(withObj);
    const std::string objText = objs.copyObject({0});
    CHECK(!objText.empty() && pasteElements(d, 0, -1, objText, s) == -1);
    CHECK(!splash::readObjectsText(text) && !objs.pasteObjects(text, std::nullopt));
    CHECK(d.historySize() == steps && d.scene().canvases[0].elements.size() == 5);
}

// Multi-selection: the selection helpers, the rubber-band query and every
// group edit as one undo step.
void testUiMultiSelect() {
    using namespace editor::uic;
    const Screen s;
    editor::Document d;
    d.reset(uiScene());
    auto names = [&](int c) {
        std::vector<std::string> out;
        for (const auto& e : d.scene().canvases[size_t(c)].elements) out.push_back(e.name);
        return out;
    };
    using Names = std::vector<std::string>;

    // The selection: sorted, primary kept apart, stale indices dropped.
    const editor::Document::UiSelection sel = selectionOf(0, {3, 0, 1, 1}, 1);
    CHECK(sel.canvas == 0 && sel.element == 1 && sel.more == std::vector<int>({0, 3}));
    CHECK(selectionOf(0, {2, 0}).element == 2 && selectionOf(0, {}).element == -1 &&
          selectionOf(0, {4}, 9).element == 4);
    d.selectUi(selectionOf(0, {0, 1, 3, 9, -2}));
    CHECK(selectedElements(d) == std::vector<int>({0, 1, 3}));
    d.selectUi(selectionOf(5, {0}));
    CHECK(selectedElements(d).empty());

    // The rubber band: what the box touches, hidden elements left out, a line by where it runs.
    const splash::UICanvas& hud = d.scene().canvases[0];
    CHECK((elementsInBox(hud, s, 90, 40, 110, 45) == std::vector<int>{0, 1}));
    CHECK((elementsInBox(hud, s, 110, 45, 90, 40) == std::vector<int>{0, 1}));  // either corner first
    CHECK((elementsInBox(hud, s, 0, 0, 1, 1) == std::vector<int>{0}));
    CHECK((elementsInBox(hud, s, 240, 140, 250, 150) == std::vector<int>{3}));
    CHECK(elementsInBox(hud, s, 200, 180, 210, 190).empty());  // beside the line's box corner, not on the line
    CHECK(elementsInBox(hud, s, 300, 0, 310, 10).empty());
    CHECK((elementsInBox(hud, s, -50, -50, 400, 400) == std::vector<int>{0, 1, 3}));
    CHECK(d.historySize() == 0);

    // One edit on several elements is one step.
    d.selectUi(selectionOf(0, {0, 1}));
    CHECK(editElements(d, 0, {0, 1}, [&](splash::UIElement& e, size_t k) {
        place(e, Rect{layout(e, s).x + 10, layout(e, s).y + int(k), 100, 50}, s);
    }));
    CHECK((layout(d.scene().canvases[0].elements[0], s) == Rect{10, 0, 100, 50}));
    CHECK((layout(d.scene().canvases[0].elements[1], s) == Rect{60, 21, 100, 50}));
    CHECK(d.historySize() == 1 && selectedElements(d) == std::vector<int>({0, 1}));
    CHECK(!editElements(d, 0, {0, 1}, [](splash::UIElement&, size_t) {}) && d.historySize() == 1);
    CHECK(!editElements(d, 0, {0, 9}, [](splash::UIElement& e, size_t) { e.name = "x"; }) && d.historySize() == 1);
    CHECK(d.undo() && (layout(d.scene().canvases[0].elements[0], s) == Rect{0, 0, 100, 50}) &&
          (layout(d.scene().canvases[0].elements[1], s) == Rect{50, 20, 100, 50}) && !d.canUndo());

    // Drag merging: many frames under one key, one step.
    for (int i = 1; i <= 5; i++)
        editElements(
            d, 0, {0, 1}, [&](splash::UIElement& e, size_t k) { place(e, Rect{i * 2 + int(k) * 50, i, 100, 50}, s); },
            "drag");
    d.endMerge();
    CHECK(d.historySize() == 1 && d.scene().canvases[0].elements[0].rect[0] == 10);
    CHECK(d.undo() && d.scene().canvases[0].elements[0].rect[0] == 0);

    // Delete: one step, undo brings them all back with the selection.
    d.selectUi(selectionOf(0, {0, 2}));
    CHECK(deleteElements(d, 0, {0, 2}));
    CHECK(names(0) == Names({"front", "line"}) && d.historySize() == 1 && d.uiSelection().element == -1 &&
          d.uiSelection().more.empty());
    CHECK(d.undo() && names(0) == Names({"back", "front", "hidden", "line"}) &&
          selectedElements(d) == std::vector<int>({0, 2}));
    CHECK(!deleteElements(d, 0, {}) && !deleteElements(d, 0, {1, 9}) && !deleteElements(d, 7, {0}) && !d.canUndo() &&
          d.canRedo());

    // Duplicate: each copy right in front of its original, in the same place (#339), the copies selected.
    CHECK(duplicateElements(d, 0, {0, 1}) == 2);
    CHECK(names(0) == Names({"back", "back (2)", "front", "front (2)", "hidden", "line"}) && d.historySize() == 1);
    CHECK((layout(d.scene().canvases[0].elements[1], s) == Rect{0, 0, 100, 50}));
    CHECK((layout(d.scene().canvases[0].elements[3], s) == Rect{50, 20, 100, 50}));
    CHECK(selectedElements(d) == std::vector<int>({1, 3}));
    CHECK(d.undo() && names(0).size() == 4);
    CHECK(duplicateElements(d, 0, {3}) == 1 &&
          d.scene().canvases[0].elements[4].from == (std::array<int, 2>{200, 100}));
    CHECK(d.undo());

    // Copy and paste of a group: both in order, the pasted ones selected, one step.
    const std::string two = copyElementsText(d, 0, {1, 0});
    CHECK(!two.empty() && copyElementsText(d, 0, {0, 9}).empty() && copyElementsText(d, 0, {}).empty());
    CHECK(pasteElements(d, 1, -1, two, s) == 2);
    CHECK(names(1) == Names({"panel", "back", "front"}) && selectedElements(d) == std::vector<int>({1, 2}) &&
          d.historySize() == 1);
    CHECK(d.undo() && names(1) == Names({"panel"}));
    // In front of an element, the group stays together.
    CHECK(pasteElements(d, 0, 0, two, s) == 2 &&
          names(0) == Names({"back", "back (2)", "front (2)", "front", "hidden", "line"}));
    CHECK(selectedElements(d) == std::vector<int>({1, 2}));
    CHECK(d.undo());

    // Pasted at a spot: the top-left of the group's box lands there, keeping how they sit to each other.
    CHECK((clipboardBounds(two, s) == Rect{0, 0, 150, 70}));
    const std::array<int, 2> at{100, 90};
    CHECK(pasteElements(d, 1, -1, two, s, &at) == 2);
    CHECK((layout(d.scene().canvases[1].elements[1], s) == Rect{100, 90, 100, 50}) &&
          (layout(d.scene().canvases[1].elements[2], s) == Rect{150, 110, 100, 50}));
    CHECK(d.undo());
    // A line counts by its endpoints: front (50..149 x 20..69) and the line (200..300 x 100..200).
    const std::string mixed = copyElementsText(d, 0, {1, 3});
    CHECK((clipboardBounds(mixed, s) == Rect{50, 20, 250, 180}));
    const std::array<int, 2> at0{0, 0};
    CHECK(pasteElements(d, 1, -1, mixed, s, &at0) == 2);
    CHECK((layout(d.scene().canvases[1].elements[1], s) == Rect{0, 0, 100, 50}) &&
          d.scene().canvases[1].elements[2].from == (std::array<int, 2>{150, 80}) &&
          d.scene().canvases[1].elements[2].to == (std::array<int, 2>{250, 180}));
    CHECK(d.undo());
    CHECK(!clipboardBounds("hello", s));

    // z-order keeps a multi-selection on the same elements.
    d.selectUi(selectionOf(0, {0, 2}, 2));
    CHECK(moveElement(d, 0, 2, 0));
    CHECK(names(0) == Names({"hidden", "back", "front", "line"}) && selectedElements(d) == std::vector<int>({0, 1}) &&
          d.uiSelection().element == 0);
    CHECK(d.undo());

    // The per-canvas limit: a paste or duplicate past it is refused with nothing changed.
    editor::Document full;
    splash::Scene sc = uiScene();
    while (int(sc.canvases[1].elements.size()) < kMaxCanvasElements - 1)
        sc.canvases[1].elements.push_back(uiBox("n", 0, 0, 4, 4));
    full.reset(sc);
    const std::string one = copyElementText(d, 0, 0);
    const size_t before = full.scene().canvases[1].elements.size();
    CHECK(before == size_t(kMaxCanvasElements - 1));
    CHECK(pasteElements(full, 1, -1, two, s) == -2);  // 254 + 2
    CHECK(duplicateElements(full, 1, {0, 1}) == -2);
    CHECK(full.historySize() == 0 && !full.dirty() && full.scene().canvases[1].elements.size() == before);
    CHECK(pasteElements(full, 1, -1, one, s) >= 0 &&
          int(full.scene().canvases[1].elements.size()) == kMaxCanvasElements);
    CHECK(pasteElements(full, 1, -1, one, s) == -2 && pasteElements(full, 1, -1, one, s, &at) == -2);
    CHECK(duplicateElements(full, 1, {0}) == -2 && full.historySize() == 1);
    CHECK(pasteElements(full, 0, -1, one, s) >= 0);  // another canvas still takes it
}

TEST(UiCanvas, testUiLayout) { testUiLayout(); }
TEST(UiCanvas, testUiHitTest) { testUiHitTest(); }
TEST(UiCanvas, testUiResize) { testUiResize(); }
TEST(UiCanvas, testUiSnap) { testUiSnap(); }
TEST(UiCanvas, testUiZOrder) { testUiZOrder(); }
TEST(UiCanvas, testUiUndo) { testUiUndo(); }
TEST(UiCanvas, testUiLoadingRename) { testUiLoadingRename(); }
TEST(UiCanvas, testUiFonts) { testUiFonts(); }
TEST(UiCanvas, testUiCanvasDefaultFont) { testUiCanvasDefaultFont(); }
TEST(UiCanvas, testUiFontSpacing) { testUiFontSpacing(); }
TEST(UiCanvas, testUiClipboard) { testUiClipboard(); }
TEST(UiCanvas, testUiMultiSelect) { testUiMultiSelect(); }
