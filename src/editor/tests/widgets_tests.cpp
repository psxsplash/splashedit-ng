#include "test_helpers.hh"

using namespace edtest;

void testListScroll() {
    CHECK(ui::maxScroll(500, 800) == 0);
    CHECK(ui::maxScroll(2000, 800) == 1200);
    CHECK(ui::clampScroll(-10, 2000, 800) == 0);
    CHECK(ui::clampScroll(5000, 2000, 800) == 1200);
    CHECK(ui::clampScroll(300, 500, 800) == 0);           // rows collapsed shorter than the view: back to the top
    CHECK(ui::scrollToShow(100, 300, 326, 800) == 100);   // in view: left alone
    CHECK(ui::scrollToShow(400, 300, 326, 800) == 300);   // above: its top at the view's top
    CHECK(ui::scrollToShow(0, 1900, 1926, 800) == 1126);  // below: its bottom at the view's bottom
    CHECK(ui::scrollToShow(0, 100, 1000, 800) == 100);    // taller than the view: its top
    const ui::Thumb none = ui::thumb(0, 500, 800);
    CHECK(none.top == 0 && none.height == 800);
    const ui::Thumb top = ui::thumb(0, 2000, 800), end = ui::thumb(1200, 2000, 800);
    CHECK(std::fabs(top.height - 320) < 1e-3f && top.top == 0);
    CHECK(std::fabs(end.top + end.height - 800) < 1e-3f);
    CHECK(ui::thumb(0, 1e6f, 800).height == ui::kMinThumb);
    CHECK(std::fabs(ui::thumbDragScroll(800 - 320, 2000, 800) - 1200) < 1e-3f);
    CHECK(ui::thumbDragScroll(10, 500, 800) == 0);
    CHECK(ui::edgeScrollSpeed(400, 100, 900, 26, 900) == 0);
    CHECK(ui::edgeScrollSpeed(100, 100, 900, 26, 900) == -900);
    CHECK(ui::edgeScrollSpeed(50, 100, 900, 26, 900) == -900);  // past the edge: full speed
    CHECK(std::fabs(ui::edgeScrollSpeed(887, 100, 900, 26, 900) - 450) < 1e-3f);
    CHECK(ui::edgeScrollSpeed(120, 100, 130, 26, 900) == 0);  // a view too short to have edges
}

// A colour picker opened from a well stays on screen (#324): under the field
// when it fits, above it near the screen's bottom, pulled in from the right
// edge, its top on screen when it is taller than the screen, and a picker
// lined up with the field's right edge (pivot 1) keeps that alignment.
void testPopupPlace() {
    const ui::PopupBox screen{0, 0, 1600, 960};
    const float W = 236, H = 290, gap = 4, m = 4;
    // Mid-screen, left-aligned: under the field, its left on the field's left.
    ui::PopupPos p = ui::popupBelow({600, 400, 900, 424}, W, H, screen, 0, gap, m);
    CHECK(p.x == 600 && p.y == 428);
    // Mid-screen, right-aligned (pivot 1): its right edge on the field's right.
    p = ui::popupBelow({600, 400, 900, 424}, W, H, screen, 1, gap, m);
    CHECK(p.x + W == 900 && p.y == 428);
    // Near the bottom: above the field, its bottom `gap` over the field's top; alignment kept.
    p = ui::popupBelow({1300, 880, 1580, 904}, W, H, screen, 1, gap, m);
    CHECK(p.y + H == 876 && p.x + W == 1580);
    p = ui::popupBelow({20, 880, 300, 904}, W, H, screen, 0, gap, m);
    CHECK(p.y + H == 876 && p.x == 20);
    // Exactly fits below (its bottom on the margin): stays below.
    p = ui::popupBelow({600, 400, 900, 960 - m - H - gap}, W, H, screen, 0, gap, m);
    CHECK(p.y == 960 - m - H);
    // Near the right edge, left-aligned: pulled in to the margin.
    p = ui::popupBelow({1500, 400, 1590, 424}, W, H, screen, 0, gap, m);
    CHECK(p.x + W == 1600 - m && p.y == 428);
    // Right-aligned to a field hanging off the left: pushed in to the left margin.
    p = ui::popupBelow({-50, 400, 100, 424}, W, H, screen, 1, gap, m);
    CHECK(p.x == m);
    // No room above or below (a short screen): clamped inside it.
    p = ui::popupBelow({600, 150, 900, 174}, W, H, {0, 0, 1600, 320}, 0, gap, m);
    CHECK(p.y >= m && p.y + H <= 320 - m);
    // Taller than the screen: its top pinned to the top margin, wherever the field is.
    for (float fy : {10.0f, 150.0f, 280.0f}) {
        p = ui::popupBelow({600, fy, 900, fy + 24}, W, 500, {0, 0, 1600, 320}, 1, gap, m);
        CHECK(p.y == m && p.x + W == 900);
    }
    // A screen not at the origin (a work area under a menu bar).
    p = ui::popupBelow({600, 30, 900, 54}, W, H, {0, 40, 1600, 960}, 0, gap, m);
    CHECK(p.y == 58);
    p = ui::popupBelow({600, 900, 900, 924}, W, H, {0, 40, 1600, 960}, 0, gap, m);
    CHECK(p.y + H == 896);
}

// A title-bar menu longer than the window is cut at the window's bottom and
// scrolls (#378); one that fits keeps its height.
void testPopupHeight() {
    CHECK(ui::popupHeight(300, 40, 960, 4) == 300);
    CHECK(ui::popupHeight(900, 40, 600, 4) == 556);  // cut: its bottom on the margin
    CHECK(ui::popupHeight(556, 40, 600, 4) == 556);  // exactly fits
    CHECK(ui::popupHeight(300, 700, 600, 4) == 0);   // opened below the window: nothing, not negative
}

// A submenu opens beside its menu (#378): right of it, its top on the row's;
// left of the menu when the right has no room; moved up near the bottom;
// one as tall as the screen keeps its top on the margin.
void testPopupBeside() {
    const ui::PopupBox screen{0, 0, 1600, 960};
    ui::PopupPos p = ui::popupBeside({300, 400, 540, 428}, 240, 300, screen, 2, 4);
    CHECK(p.x == 542 && p.y == 400);
    p = ui::popupBeside({1300, 400, 1540, 428}, 240, 300, screen, 2, 4);
    CHECK(p.x == 1058 && p.y == 400);
    p = ui::popupBeside({300, 800, 540, 828}, 240, 300, screen, 2, 4);
    CHECK(p.x == 542 && p.y == 656);
    p = ui::popupBeside({300, 800, 540, 828}, 240, 952, screen, 2, 4);
    CHECK(p.y == 4);
    p = ui::popupBeside({0, 400, 1590, 428}, 240, 300, screen, 2, 4);  // no room either side: inside the screen
    CHECK(p.x >= 4 && p.x + 240 <= 1596);
}

// A right-click menu opens at the pointer, flips left or up where it would
// cross the screen's edge, and one taller than the screen gets the screen's
// height and scrolls.
void testPopupAt() {
    const ui::PopupBox screen{0, 0, 1000, 600};
    ui::PopupFit p = ui::popupAt(300, 200, 300, 200, 200, 166, screen, 4);
    CHECK(p.x == 300 && p.y == 200 && p.h == 166);
    p = ui::popupAt(900, 500, 900, 470, 200, 166, screen, 4);  // no room right or below: left of x, bottom on flipY
    CHECK(p.x == 700 && p.y == 304 && p.h == 166);
    p = ui::popupAt(300, 500, 300, 80, 200, 166, screen,
                    4);  // no room above flipY either: moved down inside the screen
    CHECK(p.y == 4 && p.h == 166);
    p = ui::popupAt(300, 100, 300, 80, 200, 900, screen, 4);  // taller than the screen: cut to it, top on the margin
    CHECK(p.y == 4 && p.h == 592);
    p = ui::popupAt(300, 100, 300, 80, 200, 900, {0, 0, 1000, 6}, 4);  // no room at all: nothing, not negative
    CHECK(p.h == 0);
}

// The Add object picker shows as many rows as fit down to the window's
// bottom (#378): more than 10 in a tall window, at least 10 when the window
// holds them (it moves up), never more than the window holds, at least one.
void testPickerRows() {
    const float chrome = 48, rowH = 40, m = 8;
    CHECK(ui::pickerRows(30, 90, 0, 960, chrome, rowH, m, 10) == 20);
    CHECK(ui::pickerRows(5, 90, 0, 960, chrome, rowH, m, 10) == 5);  // the box shrinks to the matches
    CHECK(ui::pickerRows(0, 90, 0, 960, chrome, rowH, m, 10) == 1);  // "No matches" has a row
    CHECK(ui::pickerRows(30, 800, 0, 960, chrome, rowH, m, 10) == 10);
    CHECK(ui::pickerRows(30, 90, 0, 600, chrome, rowH, m, 10) == 11);
    CHECK(ui::pickerRows(30, 200, 0, 300, chrome, rowH, m, 10) == 5);
    CHECK(ui::pickerRows(30, 10, 0, 50, chrome, rowH, m, 10) == 1);
}

// Dragging a whole-number field moves it one per pixel at any size (#174):
// a 300 px wide element grows by 5 for 5 px, not by 15; Shift takes 10 px
// per step. Other fields keep growing with the value.
void testNumberScrub() {
    auto drag = [](float start, std::initializer_list<float> dxs, bool integer, bool fine) {
        float acc = start, shown = start;
        for (float dx : dxs) shown = ui::scrubTo(acc, dx, integer, fine);
        return shown;
    };
    CHECK(drag(300, {1, 1, 1, 1, 1}, true, false) == 305);
    CHECK(drag(300, {5}, true, false) == 305);
    CHECK(drag(300, {-3}, true, false) == 297);
    CHECK(drag(8, {1}, true, false) == 9);
    for (float start : {0.0f, 3.0f, 120.0f, 319.0f, 1000.0f}) {
        float acc = start, last = start;
        for (int px = 0; px < 40; px++) {
            const float v = ui::scrubTo(acc, 1, true, false);
            CHECK(v - last == 1);
            last = v;
        }
    }
    CHECK(drag(300, {1, 1, 1, 1, 1, 1, 1, 1, 1}, true, true) == 301);  // Shift: 0.9 px of travel rounds to 1
    CHECK(drag(300, {4}, true, true) == 300);
    CHECK(ui::scrubRate(300, true, false).step == 1);
    // Fractional fields: 1% of the value per pixel, rounded to a power of ten.
    CHECK(std::fabs(ui::scrubRate(300, false, false).perPixel - 3) < 1e-4f);
    CHECK(std::fabs(ui::scrubRate(0.5f, false, false).perPixel - 0.01f) < 1e-6f);
    CHECK(std::fabs(drag(2.0f, {1}, false, false) - 2.02f) < 1e-4f);
}

// Up and Down in a number field being typed into step the typed value (#158):
// one for whole numbers, a tenth otherwise (a hundredth with Shift); what is
// no number is left alone.
void testNumberKeyStep() {
    auto step = [](std::string t, int dir, float by) { return ui::stepTyped(t, dir, by) ? t : "(none) " + t; };
    CHECK(ui::keyStep(true, false) == 1 && ui::keyStep(true, true) == 1);
    CHECK(ui::keyStep(false, false) == 0.1f && ui::keyStep(false, true) == 0.01f);
    CHECK(step("8", 1, 1) == "9");
    CHECK(step("8", -1, 1) == "7");
    CHECK(step("0", -1, 1) == "-1");
    CHECK(step(" 12 ", 1, 1) == "13");  // spaces around it, as the commit takes them
    CHECK(step("1", -1, 1) == "0");
    CHECK(step("0.2", 1, 0.1f) == "0.3");
    CHECK(step("0.1", -1, 0.1f) == "0");
    CHECK(step("0.25", 1, 0.1f) == "0.35");
    CHECK(step("-0.05", 1, 0.1f) == "0.05");
    CHECK(step("", 1, 1) == "(none) ");
    CHECK(step("-", 1, 1) == "(none) -");
    CHECK(step("12px", 1, 1) == "(none) 12px");
    std::string t = "2";
    for (int i = 0; i < 10; i++) CHECK(ui::stepTyped(t, 1, 0.1f));
    CHECK(t == "3");
}

// A scrub on a "mixed" multi-object field (#263) moves each value by the
// drag's change, so each keeps its offset; a clamp stops only the one it
// reaches; a whole-number field rounds each result.
void testMixedScrub() {
    CHECK(ui::scrubOffset(1, 1, 1.5f, -1e9f, 1e9f, false) == 1.5f);  // the shown one
    CHECK(ui::scrubOffset(4, 1, 1.5f, -1e9f, 1e9f, false) == 4.5f);  // another keeps its 3 ahead
    CHECK(ui::scrubOffset(-2, 1, 0.25f, -1e9f, 1e9f, false) == -2.75f);
    CHECK(ui::scrubOffset(95, 50, 60, 0, 100, false) == 100);  // clamped on its own
    CHECK(ui::scrubOffset(20, 50, 60, 0, 100, false) == 30);   // while another moves the whole delta
    CHECK(ui::scrubOffset(5, 1, 0, 1, 360, false) == 4);
    CHECK(ui::scrubOffset(1, 1, 0, 1, 360, false) == 1);
    CHECK(ui::scrubOffset(10, 3, 5.4f, 0, 65535, true) == 12);  // whole numbers: rounded
    CHECK(ui::scrubOffset(10, 3, 5.6f, 0, 65535, true) == 13);
}

// What a number field takes when typed into (#376): a number, arithmetic on
// numbers with the usual precedence, or with a leading +, * or / arithmetic on
// the value there. A leading - is a negative number. Anything else, division
// by zero included, is no value and leaves the field as it was.
void testNumberExpr() {
    auto eval = [](const char* text, float current) {
        float v = -12345;
        return ui::evalNumber(text, current, v) ? v : -12345.0f;
    };
    const float none = -12345;
    // Plain numbers, as strtof took them.
    CHECK(eval("90", 0) == 90);
    CHECK(eval(" 12 ", 0) == 12);
    CHECK(eval("0.25", 0) == 0.25f);
    CHECK(eval(".5", 0) == 0.5f);
    CHECK(eval("5.", 0) == 5);
    CHECK(eval("1e3", 0) == 1000);
    CHECK(eval("2.5E-1", 0) == 0.25f);
    CHECK(eval("-5", 90) == -5);  // a negative number, not 90 - 5
    CHECK(eval("-0", 90) == 0 && !std::signbit(eval("-0", 90)));
    CHECK(eval(" -0.5 ", 90) == -0.5f);
    // Arithmetic on numbers.
    CHECK(eval("90+15", 0) == 105);
    CHECK(eval("90 + 15", 7) == 105);
    CHECK(eval("90-15", 0) == 75);
    CHECK(eval("90*2", 0) == 180);
    CHECK(eval("90/4", 0) == 22.5f);
    CHECK(eval("2+3*4", 0) == 14);  // * before +
    CHECK(eval("(2+3)*4", 0) == 20);
    CHECK(eval("10-4-3", 0) == 3);  // left to right
    CHECK(eval("64/4/2", 0) == 8);
    CHECK(eval("-(2+3)", 0) == -5);
    CHECK(eval("2*-3", 0) == -6);
    CHECK(eval("3--2", 0) == 5);
    CHECK(eval("1e2+5", 0) == 105);
    CHECK(eval("0.1+0.2", 0) == 0.3f);
    // On the value there.
    CHECK(eval("+15", 90) == 105);
    CHECK(eval("*2", 90) == 180);
    CHECK(eval("/2", 90) == 45);
    CHECK(eval("/3", 90) == 30);
    CHECK(eval(" + 15", 90) == 105);
    CHECK(eval("+-5", 90) == 85);    // subtracting from it
    CHECK(eval("*2+1", 90) == 181);  // as if the value were typed first
    CHECK(eval("+2*3", 90) == 96);
    CHECK(eval("/(1+1)", 90) == 45);
    CHECK(eval("*0.5", -8) == -4);
    CHECK(eval("+0.1", 0.2f) == 0.3f);
    // No value: the field keeps its own.
    CHECK(eval("", 90) == none);
    CHECK(eval("   ", 90) == none);
    CHECK(eval("All", 0) == none);  // a word, as the Triangles field shows (it takes 0 for All)
    CHECK(eval("12px", 0) == none);
    CHECK(eval("2+", 0) == none);
    CHECK(eval("-", 0) == none);
    CHECK(eval("+", 90) == none);
    CHECK(eval("*", 90) == none);
    CHECK(eval("5 5", 0) == none);
    CHECK(eval("(2+3", 0) == none);
    CHECK(eval("2+3)", 0) == none);
    CHECK(eval("1/0", 0) == none);
    CHECK(eval("/0", 90) == none);
    CHECK(eval("/(2-2)", 90) == none);
    CHECK(eval("inf", 0) == none);
    CHECK(eval("nan", 0) == none);
    CHECK(eval("1e39", 0) == none);  // past float
    CHECK(eval("*1e30", 1e30f) == none);
    CHECK(eval("2**3", 0) == none);
    CHECK(eval(std::string(200, '-').append("1").c_str(), 0) == none);  // no unbounded recursion
    CHECK(eval((std::string(100, '(') + "1" + std::string(100, ')')).c_str(), 0) == none);
    CHECK(eval("((((1))))", 0) == 1);
    {
        float v = 7;
        CHECK(!ui::evalNumber("1/0", 3, v) && v == 7);  // untouched
    }
}

// A typed +n, *n, /n into a mixed field works on each value from its own
// (#376): evalNumber gives it as a scale and an offset, relativeTo applies
// it, clamped and rounded as a scrub is. A plain entry is no relative one.
void testMixedTyped() {
    auto rel = [](const char* text) {
        float v = 0;
        ui::Relative r;
        r.scale = -99;
        return ui::evalNumber(text, 1, v, &r) ? r : ui::Relative{false, -99, -99};
    };
    const ui::Relative add = rel("+15"), mul = rel("*2"), div = rel("/4"), both = rel("*2+1"), plain = rel("90+15");
    CHECK(add.on && add.scale == 1 && add.offset == 15);
    CHECK(mul.on && mul.scale == 2 && mul.offset == 0);
    CHECK(div.on && div.scale == 0.25 && div.offset == 0);
    CHECK(both.on && both.scale == 2 && both.offset == 1);
    CHECK(!plain.on && plain.scale == 1 && plain.offset == 0);
    CHECK(!rel("-5").on);
    CHECK(rel("1/0").scale == -99);  // no value: untouched
    const float lo = -1e9f, hi = 1e9f;
    CHECK(ui::relativeTo(1, add, lo, hi, false) == 16);  // LampA at 1, LampB at 4: +15 puts them at 16 and 19
    CHECK(ui::relativeTo(4, add, lo, hi, false) == 19);
    CHECK(ui::relativeTo(1, mul, lo, hi, false) == 2);
    CHECK(ui::relativeTo(2.5f, mul, lo, hi, false) == 5);
    CHECK(ui::relativeTo(90, rel("/3"), lo, hi, false) == 30);
    CHECK(ui::relativeTo(0.2f, rel("+0.1"), lo, hi, false) == 0.3f);
    CHECK(ui::relativeTo(95, add, 0, 100, false) == 100);  // clamped on its own
    CHECK(ui::relativeTo(20, add, 0, 100, false) == 35);
    CHECK(ui::relativeTo(5, div, 0, 65535, true) == 1);        // whole numbers: rounded (1.25)
    CHECK(ui::relativeTo(7, rel("/2"), 0, 65535, true) == 4);  // 3.5 rounds up
    CHECK(ui::relativeTo(7, plain, lo, hi, false) == 7);       // not relative: its own
}

// A colour field's Copy / Paste text (#176): Copy writes what the field
// shows, Paste reads that back and the usual hand-typed forms, nothing else.
void testColourHex() {
    CHECK(ui::colourHex({1.0f, 0.5f, 0.0f}) == "#FF8000");
    CHECK(ui::colourHex({-1.0f, 2.0f, 0.2f}) == "#00FF33");
    auto is = [](const char* text, unsigned rgb) {
        const auto c = ui::parseColourHex(text);
        if (!c) return false;
        const unsigned want[3] = {(rgb >> 16) & 255u, (rgb >> 8) & 255u, rgb & 255u};
        for (int i = 0; i < 3; i++)
            if (std::lround((*c)[size_t(i)] * 255.0f) != long(want[i])) return false;
        return true;
    };
    CHECK(is("#FF8000", 0xFF8000));
    CHECK(is("ff8000", 0xFF8000));
    CHECK(is("  #a1B2c3\n", 0xA1B2C3));
    CHECK(is("#F80", 0xFF8800));
    CHECK(is("#000", 0x000000));
    for (const char* bad :
         {"", "#", "F80", "#FF80", "#FF80000", "FF800G", "#GG0000", "red", "# FF8000", "0xFF8000", "#FF 8000"})
        CHECK(!ui::parseColourHex(bad));
    // Round trip: what Copy writes, Paste reads back to the same field text.
    for (unsigned rgb : {0x000000u, 0x123456u, 0xFFFFFFu, 0x7F807Fu}) {
        char hex[8];
        std::snprintf(hex, sizeof hex, "#%06X", rgb);
        const auto c = ui::parseColourHex(hex);
        CHECK(c && ui::colourHex(*c) == hex);
    }
}

// One native file dialog at a time (#159): a second is refused while one is
// open, and the gate opens again once it answers.
void testDialogGate() {
    ui::DialogGate gate;
    CHECK(!gate.open());
    CHECK(gate.enter());
    CHECK(gate.open());
    CHECK(!gate.enter());  // a second dialog while the first is up
    CHECK(gate.open());
    gate.leave();
    CHECK(!gate.open());
    CHECK(gate.enter());
    // The answer comes on SDL's thread: two takers racing, one wins.
    gate.leave();
    std::atomic<int> won{0};
    std::thread a([&] { won += gate.enter(); }), b([&] { won += gate.enter(); });
    a.join();
    b.join();
    CHECK(won == 1);
}

// Borderless window chrome (#162): a maximized window has no resize edges, so
// the minimize/maximize/close buttons in the top band take their clicks, and
// the title bar still drags.
void testWindowChrome() {
    using ui::ChromeHit;
    const ui::ChromeRect bar{0, 0, 1600, 32};
    const std::vector<ui::ChromeRect> buttons{{1480, 0, 1600, 32}};
    // A point in the top band, over the close button.
    CHECK(ui::chromeHitTest(1600, 960, false, 1597, 2, bar, buttons) == ChromeHit::ResizeTopRight);
    CHECK(ui::chromeHitTest(1600, 960, true, 1597, 2, bar, buttons) == ChromeHit::Normal);
    CHECK(ui::chromeHitTest(1600, 960, false, 1500, 2, bar, buttons) == ChromeHit::ResizeTop);
    CHECK(ui::chromeHitTest(1600, 960, true, 1500, 2, bar, buttons) == ChromeHit::Normal);
    // Every edge resizes only while restored.
    CHECK(ui::chromeHitTest(1600, 960, false, 2, 500, bar, buttons) == ChromeHit::ResizeLeft);
    CHECK(ui::chromeHitTest(1600, 960, false, 1597, 500, bar, buttons) == ChromeHit::ResizeRight);
    CHECK(ui::chromeHitTest(1600, 960, false, 800, 957, bar, buttons) == ChromeHit::ResizeBottom);
    CHECK(ui::chromeHitTest(1600, 960, false, 2, 957, bar, buttons) == ChromeHit::ResizeBottomLeft);
    CHECK(ui::chromeHitTest(1600, 960, true, 2, 500, bar, buttons) == ChromeHit::Normal);
    CHECK(ui::chromeHitTest(1600, 960, true, 1597, 500, bar, buttons) == ChromeHit::Normal);
    CHECK(ui::chromeHitTest(1600, 960, true, 800, 957, bar, buttons) == ChromeHit::Normal);
    // The title bar drags in both states, including its top band when maximized.
    CHECK(ui::chromeHitTest(1600, 960, false, 800, 16, bar, buttons) == ChromeHit::Draggable);
    CHECK(ui::chromeHitTest(1600, 960, true, 800, 16, bar, buttons) == ChromeHit::Draggable);
    CHECK(ui::chromeHitTest(1600, 960, true, 800, 1, bar, buttons) == ChromeHit::Draggable);
    CHECK(ui::chromeHitTest(1600, 960, true, 800, 500, bar, buttons) == ChromeHit::Normal);
    CHECK(ui::chromeHitTest(1600, 960, true, 1500, 16, bar, buttons) == ChromeHit::Normal);
}

// UI scale on high-DPI monitors (#136): the part of the OS scale the window
// does not already carry as pixel density, the override, and the window
// chrome hit-tested in window coordinates for rectangles drawn in UI ones.
void testUiScale() {
    using ui::ChromeHit;
    // Windows / X11 at 150%: pixel-sized window, display asks for 1.5.
    CHECK(ui::contentScale(1.5f, 1.0f) == 1.5f);
    // macOS retina, Wayland at 200%: the backend already renders at density 2.
    CHECK(ui::contentScale(2.0f, 2.0f) == 1.0f);
    // Wayland fractional 150% with a 2x buffer, then scaled by the compositor.
    CHECK(ui::contentScale(3.0f, 2.0f) == 1.5f);
    // SDL could not answer: 1, never a division by zero or NaN.
    CHECK(ui::contentScale(0.0f, 1.0f) == 1.0f);
    CHECK(ui::contentScale(1.5f, 0.0f) == 1.5f);
    CHECK(ui::contentScale(std::nanf(""), 1.0f) == 1.0f);
    CHECK(ui::contentScale(1.0f, std::nanf("")) == 1.0f);
    CHECK(ui::contentScale(100.0f, 1.0f) == ui::kMaxUiScale);
    // The override wins over the display.
    CHECK(ui::contentScale(1.5f, 1.0f, 2.0f) == 2.0f);
    CHECK(ui::contentScale(2.0f, 2.0f, 0.75f) == 0.75f);
    float v = 1;
    CHECK(ui::parseUiScale("2", v) && v == 2.0f);
    CHECK(ui::parseUiScale("1.5", v) && v == 1.5f);
    CHECK(ui::parseUiScale("0.5", v) && v == 0.5f);
    CHECK(ui::parseUiScale("4", v) && v == 4.0f);
    v = 1;
    CHECK(!ui::parseUiScale("0.4", v) && v == 1);
    CHECK(!ui::parseUiScale("4.5", v) && v == 1);
    CHECK(!ui::parseUiScale("", v) && !ui::parseUiScale(nullptr, v) && !ui::parseUiScale("2x", v));
    CHECK(!ui::parseUiScale("nan", v) && !ui::parseUiScale("inf", v) && v == 1);
    CHECK(ui::toUi(300, 2) == 150 && ui::toWindow(150, 2) == 300);
    // A scripted point survives ImGui's floor in window coordinates and the
    // UI pass's division, landing on the same UI pixel.
    for (float c : {1.0f, 1.25f, 1.5f, 1.75f, 2.0f, 3.0f})
        for (int x = 0; x < 400; ++x) CHECK(std::floor(std::floor(ui::scriptedWindowCoord((float)x, c)) / c) == x);
    // The window chrome at 2x: a 40-unit title bar is 80 pixels, the close
    // button's rectangle doubles, and the resize band is 12 pixels deep.
    const ui::ChromeRect bar{0, 0, 800, 40};
    const std::vector<ui::ChromeRect> buttons{{740, 0, 800, 40}};
    CHECK(ui::resizeEdge(1) == ui::kResizeEdge && ui::resizeEdge(2) == 2 * ui::kResizeEdge &&
          ui::resizeEdge(0.1f) == 1);
    CHECK(ui::scaledChromeHitTest(1600, 960, false, 800, 60, 2, bar, buttons) == ChromeHit::Draggable);
    CHECK(ui::scaledChromeHitTest(1600, 960, false, 800, 85, 2, bar, buttons) == ChromeHit::Normal);
    CHECK(ui::scaledChromeHitTest(1600, 960, false, 1550, 40, 2, bar, buttons) == ChromeHit::Normal);
    CHECK(ui::scaledChromeHitTest(1600, 960, false, 1400, 40, 2, bar, buttons) == ChromeHit::Draggable);
    CHECK(ui::scaledChromeHitTest(1600, 960, false, 800, 10, 2, bar, buttons) == ChromeHit::ResizeTop);
    CHECK(ui::scaledChromeHitTest(1600, 960, false, 400, 10, 1, bar, buttons) == ChromeHit::Draggable);
    CHECK(ui::scaledChromeHitTest(1600, 960, true, 800, 10, 2, bar, buttons) == ChromeHit::Draggable);
    // Unscaled, the same point past the UI rectangles is the plain client area.
    CHECK(ui::scaledChromeHitTest(1600, 960, false, 400, 60, 1, bar, buttons) == ChromeHit::Normal);
    // The default window grows with the scale, but not past the usable area.
    const ui::WindowSize grown = ui::initialWindowSize(1600, 960, 1.5f, 3840, 2100);
    CHECK(grown.w == 2400 && grown.h == 1440);
    const ui::WindowSize capped = ui::initialWindowSize(1600, 960, 2.0f, 2560, 1400);
    CHECK(capped.w == 2560 && capped.h == 1400);
    const ui::WindowSize unknown = ui::initialWindowSize(1600, 960, 2.0f, 0, 0);
    CHECK(unknown.w == 3200 && unknown.h == 1920);
}

// About > Supporters: one column per 170 px, never fewer than 2 or more than 4.
static void testSupporterColumns() {
    CHECK(ui::supporterColumns(0) == 2);
    CHECK(ui::supporterColumns(339) == 2);
    CHECK(ui::supporterColumns(510) == 3);
    CHECK(ui::supporterColumns(680) == 4);
    CHECK(ui::supporterColumns(5000) == 4);
    CHECK(ui::kSupporters.size() == 3 && std::string(ui::kSupporters[0]) == "Cheeba Digga");
}

TEST(Widgets, testNumberScrub) { testNumberScrub(); }
TEST(Widgets, testNumberKeyStep) { testNumberKeyStep(); }
TEST(Widgets, testMixedScrub) { testMixedScrub(); }
TEST(Widgets, testNumberExpr) { testNumberExpr(); }
TEST(Widgets, testMixedTyped) { testMixedTyped(); }
TEST(Widgets, testDialogGate) { testDialogGate(); }
TEST(Widgets, testColourHex) { testColourHex(); }
TEST(Widgets, testWindowChrome) { testWindowChrome(); }
TEST(Widgets, testUiScale) { testUiScale(); }
TEST(Widgets, testListScroll) { testListScroll(); }
TEST(Widgets, testPopupPlace) { testPopupPlace(); }
TEST(Widgets, testPopupHeight) { testPopupHeight(); }
TEST(Widgets, testPopupBeside) { testPopupBeside(); }
TEST(Widgets, testPopupAt) { testPopupAt(); }
TEST(Widgets, testPickerRows) { testPickerRows(); }
TEST(Widgets, testSupporterColumns) { testSupporterColumns(); }
