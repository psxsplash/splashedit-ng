// core/sortcheck.hh: a scene drawn by the ordering table's rule and by true
// depth, and what differs. A triangle's place in the table is its farthest
// corner, so a long triangle in front loses to a short one behind it.
#include <cmath>

#include "navpoints.hh"
#include "sortcheck.hh"
#include "test_helpers.hh"

using namespace edtest;
using splash::sortcheck::Options;
using splash::sortcheck::Pair;
using splash::sortcheck::Pixels;
using splash::sortcheck::Tri;
using splash::sortcheck::View;

namespace {

// A quad on the plane y = h, facing up (+Y), wound so its outward normal is +Y
// in this Y-up frame (draw() back-face culls a face turned away).
void quad(std::vector<Tri>& t, float h, float x0, float z0, float x1, float z1, uint32_t obj) {
    const splash::Vec3 a{x0, h, z0}, b{x1, h, z0}, c{x1, h, z1}, d{x0, h, z1};
    t.push_back({{a, c, b}, obj, false});
    t.push_back({{a, d, c}, obj, false});
}

// A box's four sides from y0 to y1, facing out.
void post(std::vector<Tri>& t, float r, float y0, float y1, uint32_t obj) {
    const float xs[4] = {-r, r, r, -r}, zs[4] = {-r, -r, r, r};
    for (int i = 0; i < 4; i++) {
        const int j = (i + 1) % 4;
        const splash::Vec3 a{xs[i], y0, zs[i]}, b{xs[j], y0, zs[j]}, c{xs[j], y1, zs[j]}, d{xs[i], y1, zs[i]};
        t.push_back({{a, c, b}, obj, false});
        t.push_back({{a, d, c}, obj, false});
    }
}

int wrongPixels(const std::vector<Tri>& tris, const View& v, const Options& o) {
    Pixels px;
    splash::sortcheck::draw(tris, nullptr, v, o, px);
    int n = 0;
    for (size_t i = 0; i < px.console.size(); i++) n += splash::sortcheck::wrong(px, i, o);
    return n;
}

}  // namespace

// A single flat quad has no second surface to sort against: zero wrong pixels,
// and it draws something (positive control that the rasterizer is pointed right).
void testSortClean() {
    std::vector<Tri> tris;
    quad(tris, 0, -50, 1, 50, 200, 0);  // one big ground quad in GTE units
    Options o;
    View v{{0, 180, 1}, 0, 0.3f};  // eye a little up, looking forward and down
    Pixels px;
    splash::sortcheck::draw(tris, nullptr, v, o, px);
    int drawn = 0, bad = 0;
    for (size_t i = 0; i < px.truth.size(); i++) {
        drawn += px.truth[i] != Pixels::kNone;
        bad += splash::sortcheck::wrong(px, i, o);
    }
    CHECK(drawn > 1000);  // the quad fills much of the view
    CHECK(bad == 0);
}

// A post standing on a floor sorts right; sunk through it, its buried part
// draws over the floor and the two cross.
void testSortInterpenetration() {
    const Options o;
    const View v{{0, 160, -300}, 0, 0.35f};
    for (bool sunk : {false, true}) {
        std::vector<Tri> t;
        quad(t, 0, -400, -280, 400, 400, 0);
        post(t, 30, sunk ? -80.f : 0.f, 120, 1);
        const int bad = wrongPixels(t, v, o);
        CHECK(sunk ? bad > 100 : bad == 0);
        CHECK(splash::sortcheck::meshesCross(&t[0], 2, &t[2], t.size() - 2, 1.f) == sunk);
    }
}

// Two triangles of floor running under the camera, cut at the near plane and
// split near it: every pixel under the horizon is still floor, at its depth.
void testSortNearFloor() {
    using splash::sortcheck::kHeight, splash::sortcheck::kWidth;
    const Options o;
    const float eyeY = 90, pitch = 0.4f;
    std::vector<Tri> t;
    quad(t, 0, -3000, -3000, 3000, 3000, 0);
    Pixels px;
    const View v{{0, eyeY, 0}, 0, pitch};
    splash::sortcheck::draw(t, nullptr, v, o, px);
    int floor = 0, holes = 0, off = 0;
    for (int y = 0; y < kHeight; y++)
        for (int x = 0; x < kWidth; x++) {
            // How far the pixel's ray drops per unit of depth: where it meets the floor.
            const float up = -(float(y) + 0.5f - kHeight * 0.5f) / (v.h * 0.5f);
            const float down = std::sin(pitch) - up * std::cos(pitch);
            if (down <= 0 || eyeY / down > 2000) continue;
            const float z = eyeY / down;
            floor++;
            const size_t i = size_t(y * kWidth + x);
            if (px.truth[i] == Pixels::kNone)
                holes++;
            else if (std::abs(px.truthZ[i] - z) > z * 0.02f)
                off++;
        }
    CHECK(floor > 10000);
    CHECK(holes == 0);
    CHECK(off == 0);
}

// A floor in front of a short wall that hangs below it: the
// floor's farthest corner is past the wall, so the wall behind draws over it.
// Cut into strips, the floor's near strips win again.
void testSortAccumulate() {
    const View v{{0, 100, -200}, 0, 0.2f};
    const Options o;
    int worst[2] = {};
    for (int strips : {1, 16}) {
        std::vector<Tri> t;
        for (int i = 0; i < strips; i++)
            quad(t, 0, -200, -190 + 590.f * float(i) / float(strips), 200, -190 + 590.f * float(i + 1) / float(strips),
                 0);
        const splash::Vec3 a{-50, -80, 60}, b{50, -80, 60}, c{50, 0, 60}, d{-50, 0, 60};
        t.push_back({{a, c, b}, 1, false});
        t.push_back({{a, d, c}, 1, false});
        Pixels px;
        splash::sortcheck::draw(t, nullptr, v, o, px);
        std::vector<Pair> pairs;
        splash::sortcheck::accumulate(t, px, 7, o, pairs);
        for (const Pair& p : pairs) {
            CHECK(p.behind == 1 && p.front == 0 && p.view == 7 && p.views == 1);
            CHECK(t[p.behindTri].object == 1 && t[p.frontTri].object == 0);
            worst[strips > 1] = p.worst;
        }
    }
    CHECK(worst[0] > 200);
    CHECK(worst[1] < worst[0] / 4);
}

// Which nav region a head at a height stands on, and the topmost for a camera.
void testNavRegionUnder() {
    splash::ExportStats s;
    auto region = [&](float x0, float x1, float y) {
        s.navOutlines.push_back({{x0, y, 0}, {x1, y, 0}, {x1, y, 4}, {x0, y, 4}});
        s.navInfo.push_back({});
        s.navInfo.back().planeD = y;
    };
    region(0, 4, 0), region(2, 6, 3);
    CHECK(splash::navRegionUnder(s, 1, 1, 1.8f) == 0 && splash::navRegionUnder(s, 3, 1, 1.8f) == 0);
    CHECK(splash::navRegionUnder(s, 3, 1, 4.8f) == 1 && splash::navRegionUnder(s, 3, 1, 1e9f) == 1);
    CHECK(splash::navRegionUnder(s, 5, 1, 1.8f) == -1 && splash::navRegionUnder(s, 7, 1, 1e9f) == -1);
}

TEST(SortCheck, testNavRegionUnder) { testNavRegionUnder(); }
TEST(SortCheck, testSortClean) { testSortClean(); }
TEST(SortCheck, testSortNearFloor) { testSortNearFloor(); }
TEST(SortCheck, testSortInterpenetration) { testSortInterpenetration(); }
TEST(SortCheck, testSortAccumulate) { testSortAccumulate(); }
