#include "test_helpers.hh"

using namespace edtest;

void testGpuRaster() {
    using gpuraster::Gpu;
    auto px = [](const Gpu& g, int x, int y) { return g.at(x, y); };
    auto count = [](const Gpu& g, int x0, int y0, int x1, int y1, uint16_t v) {
        int n = 0;
        for (int y = y0; y <= y1; ++y)
            for (int x = x0; x <= x1; ++x) n += g.at(x, y) == v;
        return n;
    };
    // Fill rule: (0,0) (4,0) (0,4) covers x + y < 4: 4 + 3 + 2 + 1 pixels; its mirror across the
    // shared diagonal takes the other 6 of the 4x4 square, neither overlapping nor leaving a gap.
    {
        const Gpu g = gpdRender(
            {0x200000f8, gpdXY(0, 0), gpdXY(4, 0), gpdXY(0, 4), 0x2000f800, gpdXY(4, 0), gpdXY(0, 4), gpdXY(4, 4)});
        CHECK(count(g, 0, 0, 7, 7, 0x001f) == 10);
        CHECK(count(g, 0, 0, 7, 7, 0x03e0) == 6);
        CHECK(px(g, 3, 0) == 0x001f && px(g, 0, 3) == 0x001f && px(g, 3, 1) == 0x03e0 && px(g, 3, 3) == 0x03e0);
        CHECK(px(g, 4, 0) == 0 && px(g, 0, 4) == 0 && px(g, 4, 4) == 0);  // lower-right edges excluded
        // The quad 0,0 4,0 0,4 4,4 as one command: the same 16 pixels, owned by it.
        const gpudump::CommandList l = gpdFrame({0x280000f8, gpdXY(0, 0), gpdXY(4, 0), gpdXY(0, 4), gpdXY(4, 4)});
        Gpu q;
        gpuraster::replay(l, l.commands.size(), q);
        CHECK(count(q, 0, 0, 7, 7, 0x001f) == 16 && q.owner[0] == l.drawn[0] && q.owner[3 * 1024 + 3] == l.drawn[0] &&
              q.owner[4] == -1);
    }
    // 4-bit CLUT lookup: texel u takes nibble u & 3 of its halfword, the low nibble first.
    const std::vector<uint32_t> clutAndTex = {
        0xa0000000, gpdXY(0, 500), gpdXY(16, 1),  // CLUT at 0,500: entry i = 0x0100 + i
        0x01010100, 0x01030102,    0x01050104,   0x01070106,   0x01090108,  0x010b010a,
        0x010d010c, 0x010f010e,    0xa0000000,   gpdXY(64, 0), gpdXY(2, 1), 0x76543210,  // texels 0..7 at page 64,0
    };
    {
        std::vector<uint32_t> f = clutAndTex;
        f.insert(f.end(),
                 {0xe1000001, 0x65000000, gpdXY(0, 10), (500u << 6) << 16, gpdXY(8, 1)});  // raw textured rect 8x1
        const Gpu g = gpdRender(f);
        bool ok = true;
        for (int u = 0; u < 8; ++u) ok = ok && px(g, u, 10) == 0x0100 + u;
        CHECK(ok);
    }
    // From an odd texel a rectangle repeats the texel left of each multiple of 16, as on a console.
    {
        std::vector<uint32_t> f = {0xa0000000, gpdXY(0, 500), gpdXY(16, 1)};
        for (uint32_t i = 0; i < 16; i += 2) f.push_back((0x0101 + i) << 16 | (0x0100 + i));
        f.insert(f.end(), {0xa0000000, gpdXY(64, 0), gpdXY(8, 1), 0x76543210, 0xfedcba98, 0x76543210, 0xfedcba98});
        f.insert(f.end(), {0xe1000001, 0x65000000, gpdXY(0, 10), (500u << 6) << 16 | 13, gpdXY(8, 1)});
        f.insert(f.end(), {0x65000000, gpdXY(0, 11), (500u << 6) << 16 | 12, gpdXY(8, 1)});
        const Gpu g = gpdRender(f);
        const int odd[8] = {13, 14, 15, 15, 1, 2, 3, 4};
        bool ok = true;
        for (int i = 0; i < 8; ++i)
            ok = ok && px(g, i, 10) == 0x0100 + odd[i] && px(g, i, 11) == 0x0100 + (12 + i) % 16;
        CHECK(ok);
    }
    // A line: 303 to the right, 100 down. The flat ones start half a pixel further on. The other way round it is the
    // same one, with the steps counted back.
    {
        std::vector<std::array<int, 3>> there, back;
        gpuraster::line(8, 100, 311, 200, [&](int x, int y, int i, int) { there.push_back({x, y, i}); });
        gpuraster::line(311, 200, 8, 100, [&](int x, int y, int i, int n) { back.push_back({x, y, n - i}); });
        CHECK(there.size() == 304 && there == back);
        CHECK(there[1] == (std::array<int, 3>{9, 100, 1}) && there[2][1] == 101 && there.back()[1] == 200);
    }
    // 8-bit: texel u takes byte u & 1.
    {
        std::vector<uint32_t> f = clutAndTex;
        f.insert(f.end(), {0xa0000000, gpdXY(64, 1), gpdXY(1, 1), 0x00000705,  // texels 5 and 7 on row 1
                           0xe1000081, 0x65000000, gpdXY(0, 11), (500u << 6) << 16 | 0x0100, gpdXY(2, 1)});
        const Gpu g = gpdRender(f);
        CHECK(px(g, 0, 11) == 0x0105 && px(g, 1, 11) == 0x0107);
    }
    // Semi-transparency: back (16,16,16), front (8,8,8) in each mode; opaque beside it.
    {
        const uint32_t back = 0x02808080, frontC = 0x00404040;
        std::vector<uint32_t> f = {back, gpdXY(0, 0), gpdXY(64, 8)};
        for (uint32_t mode = 0; mode < 4; ++mode)
            f.insert(f.end(), {0xe1000000 | mode << 5, 0x62000000 | frontC, gpdXY(int(mode) * 8, 0), gpdXY(4, 4)});
        f.insert(f.end(), {0x60000000 | frontC, gpdXY(40, 0), gpdXY(4, 4)});
        const Gpu g = gpdRender(f);
        auto grey = [](int v) { return uint16_t(v | v << 5 | v << 10); };
        CHECK(px(g, 1, 1) == grey(12));   // B/2 + F/2
        CHECK(px(g, 9, 1) == grey(24));   // B + F
        CHECK(px(g, 17, 1) == grey(8));   // B - F
        CHECK(px(g, 25, 1) == grey(18));  // B + F/4
        CHECK(px(g, 41, 1) == grey(8));   // opaque
        CHECK(px(g, 5, 5) == grey(16));   // untouched back
    }
    // Textured semi-transparency only where the texel has bit 15; a texel of 0 is not drawn.
    {
        const Gpu g = gpdRender({0x02808080, gpdXY(0, 0), gpdXY(16, 4), 0xa0000000, gpdXY(128, 0), gpdXY(4, 1),
                                 0xa1080000, 0x21080000, 0xe1000102 | 1u << 5, 0x67000000, gpdXY(0, 0), 0,
                                 gpdXY(4, 1)});  // 15-bit page 128,0, B+F, raw semi rect
        auto grey = [](int v) { return uint16_t(v | v << 5 | v << 10); };
        CHECK(px(g, 0, 0) == grey(16));                            // texel 0: transparent
        CHECK(px(g, 1, 0) == (grey(24) | 0x8000));                 // bit 15: blended, keeps its mask bit
        CHECK(px(g, 2, 0) == grey(16) && px(g, 3, 0) == grey(8));  // 0 transparent; 0x2108 opaque
    }
    // Mask: check protects pixels with bit 15; set marks what is drawn.
    {
        const Gpu g = gpdRender(
            {0xa0000000, gpdXY(0, 0), gpdXY(2, 1), 0x00018001, 0xe6000003, 0x6000001f, gpdXY(0, 0), gpdXY(2, 1)});
        CHECK(px(g, 0, 0) == 0x8001);             // protected
        CHECK(px(g, 1, 0) == (0x8000 | 0x0003));  // drawn ((0x1f >> 3) = 3 red), mask set
    }
    // Texture window: mask x 1 (8 texels), offset 0: u 8..15 read u 0..7.
    {
        std::vector<uint32_t> f = {0xa0000000, gpdXY(256, 0), gpdXY(16, 1)};
        for (int i = 0; i < 16; i += 2) f.push_back(uint32_t(0x100 + i) | uint32_t(0x100 + i + 1) << 16);
        f.insert(f.end(), {0xe1000104, 0xe2000001, 0x65000000, gpdXY(0, 0), 0, gpdXY(16, 1)});
        const Gpu g = gpdRender(f);
        bool ok = true;
        for (int u = 0; u < 8; ++u) ok = ok && px(g, u, 0) == 0x100 + u && px(g, u + 8, 0) == 0x100 + u;
        CHECK(ok);
    }
    // Drawing area and offset: a 10x10 rect at -1,-1 with offset 1,1 lands at 0,0; only 2..5 x 2..5 is drawn.
    {
        const Gpu g = gpdRender({0x600000f8, gpdXY(-1, -1), gpdXY(10, 10)},
                                {0xe1000000, 0xe2000000, 0xe3000000 | 2u << 10 | 2u, 0xe4000000 | 5u << 10 | 5u,
                                 0xe5000000 | 1u << 11 | 1u, 0xe6000000});
        CHECK(count(g, 0, 0, 15, 15, 0x001f) == 16 && px(g, 2, 2) == 0x001f && px(g, 5, 5) == 0x001f &&
              px(g, 6, 5) == 0 && px(g, 1, 2) == 0);
    }
    // Dither: a gouraud triangle of constant 104 (13 * 8) dithers by position on the hardware, not in redux mode.
    {
        const std::vector<uint32_t> tri = {0x30686868, gpdXY(0, 0), 0x686868, gpdXY(16, 0), 0x686868, gpdXY(0, 16)};
        const std::vector<uint32_t> st = {0xe1000200, 0xe2000000, 0xe3000000, 0xe4000000 | 511u << 10 | 1023u,
                                          0xe5000000, 0xe6000000};
        const Gpu hw = gpdRender(tri, st), rx = gpdRender(tri, st, gpuraster::Options::redux());
        CHECK((px(hw, 0, 0) & 31) == 12 && (px(hw, 1, 0) & 31) == 13 && (px(hw, 0, 1) & 31) == 13 &&
              (px(hw, 1, 1) & 31) == 12);
        CHECK((px(rx, 0, 0) & 31) == 13 && (px(rx, 1, 1) & 31) == 13);
    }
    // Modulation: 0x80 is neutral, 0x40 halves.
    {
        const Gpu g = gpdRender({0xa0000000, gpdXY(256, 0), gpdXY(2, 1), 0x00140014, 0xe1000104, 0x64808080,
                                 gpdXY(0, 0), 0, gpdXY(1, 1), 0x64404040, gpdXY(1, 0), 0, gpdXY(1, 1)});
        CHECK(px(g, 0, 0) == 0x14 && px(g, 1, 0) == 0x0a);
    }
    // Replay to a step and back: the owner of a pixel follows.
    {
        const gpudump::CommandList l =
            gpdFrame({0x600000f8, gpdXY(0, 0), gpdXY(4, 4), 0x6000f800, gpdXY(2, 2), gpdXY(4, 4)});
        Gpu g;
        gpuraster::replay(l, size_t(l.drawn[1]) + 1, g);
        CHECK(g.owner[3 * 1024 + 3] == l.drawn[1] && g.owner[0] == l.drawn[0]);
        gpuraster::replay(l, size_t(l.drawn[0]) + 1, g);
        CHECK(g.owner[3 * 1024 + 3] == l.drawn[0] && g.at(3, 3) == 0x001f);
    }
}

TEST(Gpu, testGpuRaster) { testGpuRaster(); }
