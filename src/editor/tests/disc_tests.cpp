#include "test_helpers.hh"

using namespace edtest;

// Licence files of every accepted size give the same sectors; another size is
// an error that names it.
void testDiscLicenceParse() {
    using namespace disctest;
    const std::vector<uint8_t>& lic = splash::psxsplashLicence();
    CHECK(lic.size() == 28032);
    std::vector<std::vector<uint8_t>> f = fixtures();
    CHECK(f.size() == 6);
    const size_t sizes[6] = {28032, 28224, 24576, 37376, 37632, 32768};
    std::vector<std::vector<splash::LicenceSector>> parsed;
    for (size_t k = 0; k < f.size(); k++) {
        CHECK(f[k].size() == sizes[k]);
        std::string error;
        parsed.push_back(splash::parseLicence(f[k], error));
        CHECK(error.empty());
        CHECK(parsed[k].size() == (k < 3 ? 12u : 16u));
    }
    // Each sector: the file's subheader (00 00 08 00 x2) and its 2048 data
    // bytes; past them zero.
    bool payloads = true;
    for (size_t k = 0; k < parsed.size(); k++)
        for (size_t i = 0; i < parsed[k].size(); i++) {
            const uint8_t* s = lic.data() + (i < 12 ? i : i - 12) * 2336;
            const splash::LicenceSector& p = parsed[k][i];
            bool tailZero = std::all_of(p.data + 2048, p.data + sizeof p.data, [](uint8_t v) { return v == 0; });
            if (std::memcmp(p.sub, s, 8) != 0 || std::memcmp(p.data, s + 8, 2048) != 0 || !tailZero) {
                std::fprintf(stderr, "licence fixture %zu (%zu bytes) sector %zu differs\n", k, f[k].size(), i);
                payloads = false;
            }
        }
    CHECK(payloads);
    CHECK(sameSectors(parsed[0], parsed[1]) && sameSectors(parsed[0], parsed[2]));
    CHECK(sameSectors(parsed[3], parsed[4]) && sameSectors(parsed[3], parsed[5]));

    // A Form 2 sector keeps all 2324 data bytes and its subheader verbatim.
    std::vector<uint8_t> form2 = f[3];
    const uint8_t sub2[8] = {1, 2, 0x24, 3, 1, 2, 0x24, 3};
    std::memcpy(&form2[13 * 2336], sub2, 8);
    form2[13 * 2336 + 8 + 2323] = 0x5a;
    std::string error;
    std::vector<splash::LicenceSector> p2 = splash::parseLicence(form2, error);
    CHECK(p2.size() == 16 && std::memcmp(p2[13].sub, sub2, 8) == 0 && p2[13].data[2323] == 0x5a);

    // Any other size is refused, by size.
    std::string bad;
    CHECK(splash::parseLicence(std::vector<uint8_t>(1000, 0), bad).empty());
    CHECK(bad.find("1000") != std::string::npos && bad.find("28032") != std::string::npos &&
          bad.find("2048") != std::string::npos);
    std::string none;
    CHECK(splash::parseLicence({}, none).empty() && none.find(" 0 bytes") != std::string::npos);
    std::string big;
    CHECK(splash::parseLicence(std::vector<uint8_t>(28032 + 1, 0), big).empty() &&
          big.find("28033") != std::string::npos);
}

// The America/Europe licence layout: zeros in sectors 0-3 and after the
// text, a bottom line of up to 38 bytes, no '\n'; Japan stays the default.
void testDiscLicenceRegion() {
    std::string error;
    std::vector<splash::LicenceSector> ps = splash::parseLicence(splash::psxsplashLicence(), error);
    const std::vector<uint8_t> tmd = splash::licenceTmd(ps);
    CHECK(splash::licenceRegionOf(ps) == splash::LicenceRegion::Japan);
    const std::string usBottom = "Sony Computer Entertainment Amer  ica ";
    CHECK(usBottom.size() == 38);
    // Sectors 0-3 data zero, no '\n' in sectors 0-4, sector 4 the top line
    // space-padded to 32, `bottom` from [32], zeros after it.
    auto westLayout = [&](const std::vector<uint8_t>& b, const std::string& bottom) {
        if (b.size() != 28032) return false;
        bool ok = true;
        for (size_t i = 0; i < 5; i++)
            for (size_t k = 0; k < 2048; k++) {
                const uint8_t v = b[i * 2336 + 8 + k];
                ok = ok && v != '\n' && (i == 4 || v == 0);
            }
        const uint8_t* s4 = b.data() + 4 * 2336 + 8;
        ok = ok && std::memcmp(s4, "HELLO                           ", 32) == 0 &&
             std::memcmp(s4 + 32, bottom.data(), bottom.size()) == 0;
        for (size_t k = 32 + bottom.size(); k < 2048; k++) ok = ok && s4[k] == 0;
        return ok;
    };
    for (splash::LicenceRegion r : {splash::LicenceRegion::America, splash::LicenceRegion::Europe}) {
        std::vector<uint8_t> b, w, jp;
        CHECK(splash::buildLicence(tmd, "HELLO", usBottom, b, error, r) && westLayout(b, usBottom));
        // A short bottom line is space-padded to 32, then zeros.
        CHECK(splash::buildLicence(tmd, "HELLO", "WORLD", w, error, r) &&
              westLayout(w, "WORLD                           "));
        std::vector<splash::LicenceSector> back = splash::parseLicence(b, error);
        CHECK(splash::licenceText(back) ==
              std::make_pair(std::string("HELLO"), std::string("Sony Computer Entertainment Amer  ica")));
        CHECK(back.size() == 12 && splash::licenceRegionOf(back) == splash::LicenceRegion::America);
        std::vector<splash::LicenceSector> wback = splash::parseLicence(w, error);
        CHECK(splash::licenceText(wback) == std::make_pair(std::string("HELLO"), std::string("WORLD")));
        CHECK(wback.size() == 12 && splash::licenceRegionOf(wback) == splash::LicenceRegion::America);
        // The logo sectors are the same as Japan's.
        CHECK(splash::buildLicence(tmd, "HELLO", "WORLD", jp, error) && w.size() == jp.size() &&
              std::memcmp(jp.data() + 5 * 2336, w.data() + 5 * 2336, 7 * 2336) == 0);
    }
    std::vector<uint8_t> out;
    CHECK(!splash::buildLicence(tmd, "a", std::string(39, 'x'), out, error, splash::LicenceRegion::America) &&
          error.find("Bottom line: the line is 39 bytes; at most 38") != std::string::npos);
    CHECK(!splash::buildLicence(tmd, "a", std::string(33, 'x'), out, error) &&
          error.find("Bottom line: the line is 33 bytes; at most 32") != std::string::npos);
    CHECK(!splash::buildLicence(tmd, std::string(33, 'x'), "b", out, error, splash::LicenceRegion::Europe) &&
          error.find("Top line: the line is 33 bytes") != std::string::npos);
    CHECK(splash::buildLicence(tmd, "a", "b", out, error, splash::LicenceRegion::Japan) && out[8] == '0' &&
          out[4 * 2336 + 8 + 64] == '\n');
    std::vector<uint8_t> jpSame;
    CHECK(splash::buildLicence(tmd, splash::licenceText(ps).first, splash::licenceText(ps).second, jpSame, error,
                               splash::LicenceRegion::Japan) &&
          jpSame == splash::psxsplashLicence());
    splash::LicenceRegion r = splash::LicenceRegion::Japan;
    CHECK(splash::parseLicenceRegion("america", r) && r == splash::LicenceRegion::America);
    CHECK(splash::parseLicenceRegion("europe", r) && r == splash::LicenceRegion::Europe);
    CHECK(splash::parseLicenceRegion("japan", r) && r == splash::LicenceRegion::Japan);
    CHECK(!splash::parseLicenceRegion("usa", r) && !splash::parseLicenceRegion("America", r) &&
          r == splash::LicenceRegion::Japan);
    CHECK(std::string(splash::licenceRegionName(splash::LicenceRegion::Europe)) == "europe");
}

// buildLicence from the psxsplash licence's own TMD and text lines gives the
// embedded licence back byte for byte; bad TMDs and lines are refused.
void testDiscLicenceBuild() {
    const std::vector<uint8_t>& lic = splash::psxsplashLicence();
    std::string error;
    std::vector<splash::LicenceSector> sectors = splash::parseLicence(lic, error);
    CHECK(sectors.size() == 12);
    std::vector<uint8_t> tmd = splash::licenceTmd(sectors);
    CHECK(tmd.size() == 14336);
    splash::TmdCheck c = splash::checkLicenceTmd(tmd);
    CHECK(c.ok && c.error.empty() && c.triangles == 256);
    const std::string top(reinterpret_cast<const char*>(sectors[4].data), 32);
    const std::string bottom(reinterpret_cast<const char*>(sectors[4].data + 32), 32);
    std::vector<uint8_t> built;
    CHECK(splash::buildLicence(tmd, top, bottom, built, error) && error.empty());
    CHECK(built.size() == lic.size());
    bool same = built == lic;
    if (!same && built.size() == lic.size())
        for (size_t i = 0; i < lic.size(); i++)
            if (built[i] != lic[i]) {
                std::fprintf(stderr, "built licence differs at %zu: 0x%02x, the embedded one 0x%02x\n", i, built[i],
                             lic[i]);
                break;
            }
    CHECK(same);
    std::pair<std::string, std::string> text = splash::licenceText(sectors);
    CHECK(text.first == "     Created wit        h");
    CHECK(text.second == "                psxsplash");
    // Trimmed lines build the same licence (buildLicence pads with spaces).
    std::vector<uint8_t> trimmed;
    CHECK(splash::buildLicence(tmd, text.first, text.second, trimmed, error) && trimmed == lic);
    CHECK(splash::licenceTmd({}).empty() && splash::licenceText({}).first.empty());

    // Refusals, each naming its check; `out` is left alone.
    auto refused = [&](const std::vector<uint8_t>& t, const std::string& a, const std::string& b, const char* why) {
        std::vector<uint8_t> out = {1, 2, 3};
        std::string e;
        bool ok = splash::buildLicence(t, a, b, out, e);
        if (ok || e.find(why) == std::string::npos || out.size() != 3)
            std::fprintf(stderr, "licence build: expected refusal with \"%s\", got \"%s\"\n", why, e.c_str());
        return !ok && e.find(why) != std::string::npos && out.size() == 3;
    };
    std::vector<uint8_t> magic = tmd;
    magic[0] = 0x40;
    CHECK(refused(magic, "a", "b", "0x41"));
    std::vector<uint8_t> big = tmd;
    big.push_back(0);
    CHECK(refused(big, "a", "b", "14337"));
    CHECK(refused(std::vector<uint8_t>(12, 0), "a", "b", " 12 bytes"));
    std::vector<uint8_t> mode = tmd;
    mode[12 + 28 + 3] = 0x21;  // the first primitive's mode
    CHECK(refused(mode, "a", "b", "mode 0x21"));
    std::vector<uint8_t> past = tmd;
    past[12 + 7] = 0x10;  // n_vert far past the end
    CHECK(refused(past, "a", "b", "vertex table"));
    CHECK(refused(tmd, std::string(33, 'x'), "b", "Top line: the line is 33 bytes"));
    CHECK(refused(tmd, "a", "caf\xe9", "Bottom line: byte 4 is 0xe9"));
    CHECK(refused(tmd, "be\x07l", "b", "byte 3 is 0x07"));
    CHECK(splash::licenceLineError(std::string(32, '~')).empty() && splash::licenceLineError("").empty());

    // A TMD smaller than one sector: one triangle, three vertices, one normal.
    std::vector<uint8_t> small;
    auto u32 = [&](uint32_t v) {
        for (int k = 0; k < 4; k++) small.push_back(uint8_t(v >> (8 * k)));
    };
    u32(0x41), u32(0), u32(1);
    u32(28 + 16), u32(3), u32(28 + 16 + 24), u32(1), u32(28), u32(1), u32(0);
    small.insert(small.end(), {4, 3, 0x20, 0x20, 0xff, 0xff, 0xff, 0x20, 0, 0, 0, 0, 1, 0, 2, 0});
    small.resize(small.size() + 24 + 8, 0x11);
    CHECK(small.size() == 88);
    splash::TmdCheck sc = splash::checkLicenceTmd(small);
    CHECK(sc.ok && sc.triangles == 1);
    std::vector<uint8_t> sb;
    CHECK(splash::buildLicence(small, "HELLO", "WORLD", sb, error) && sb.size() == 28032);
    const uint8_t* s5 = sb.data() + 5 * 2336 + 8;
    CHECK(std::memcmp(s5, small.data(), small.size()) == 0);
    // Past the TMD's end, and every later sector, is the filler sectors 0-3 have.
    const uint8_t* filler = lic.data() + 8;
    CHECK(std::memcmp(s5 + 88, filler + 88, 2048 - 88) == 0);
    bool rest = true;
    for (int i = 6; i < 12; i++) rest = rest && std::memcmp(sb.data() + i * 2336 + 8, filler, 2048) == 0;
    CHECK(rest);
    const uint8_t* s4 = sb.data() + 4 * 2336 + 8;
    CHECK(std::memcmp(s4, "HELLO                           WORLD                           \n", 65) == 0);
    CHECK(std::memcmp(s4 + 65, filler + 65, 2048 - 65) == 0);
    std::vector<splash::LicenceSector> back = splash::parseLicence(sb, error);
    CHECK(splash::licenceText(back) == std::make_pair(std::string("HELLO"), std::string("WORLD")));
}

// disc.json, and resolving a licence by name, by relative path and by a bad file.
void testDiscSettings() {
    using namespace disctest;
    const fs::path dir = g_outDir / "discsettings";
    fs::remove_all(dir);
    fs::create_directories(dir / "lic");

    CHECK(splash::readDiscSettings(dir / "disc.json").volume.empty());
    CHECK(splash::readDiscSettings({}).licence.empty());
    CHECK(!splash::writeDiscSettings({}, {}));
    splash::DiscSettings s;
    s.volume = "My Game";
    s.licence = "lic/system.sys";
    CHECK(splash::writeDiscSettings(dir / "disc.json", s));
    splash::DiscSettings back = splash::readDiscSettings(dir / "disc.json");
    CHECK(back.volume == "My Game" && back.licence == "lic/system.sys");
    std::ofstream(dir / "odd.json", std::ios::binary) << R"({"volume": 5, "licence": "psxsplash"})";
    splash::DiscSettings odd = splash::readDiscSettings(dir / "odd.json");
    CHECK(odd.volume.empty() && odd.licence == "psxsplash");
    std::ofstream(dir / "junk.json", std::ios::binary) << "not json";
    CHECK(splash::readDiscSettings(dir / "junk.json").licence.empty());

    std::string error;
    // "" (the default, and what older disc.json files hold) is the psxsplash licence.
    CHECK(splash::resolveLicence("", dir, error).size() == 12 && error.empty());
    CHECK(splash::resolveLicence("none", dir, error).empty() && error.empty());
    CHECK(splash::resolveLicence("psxsplash", dir, error).size() == 12 && error.empty());
    writeBytes(dir / "lic" / "system.sys", fixtures()[5]);
    CHECK(splash::resolveLicence("lic/system.sys", dir, error).size() == 16 && error.empty());
    writeBytes(dir / "lic" / "short.dat", std::vector<uint8_t>(1000, 0));
    CHECK(splash::resolveLicence("lic/short.dat", dir, error).empty());
    CHECK(error.find("short.dat") != std::string::npos && error.find("1000") != std::string::npos);
    error.clear();
    CHECK(splash::resolveLicence("lic/missing.dat", dir, error).empty() &&
          error.find("missing.dat") != std::string::npos);

    // The volume name rule the editor's Disc section shows and types by.
    CHECK(splash::volumeName("my game-1_x") == "MYGAME1_X");
    CHECK(splash::volumeName(" -.").empty());
    CHECK(splash::volumeName(std::string(40, 'a')) == std::string(31, 'A'));
    CHECK(splash::discVolume("", "courtyard") == "COURTYARD");
    CHECK(splash::discVolume("disc 2", "courtyard") == "DISC2");
    CHECK(splash::discVolume("", "-.-") == "PSXSPLASH");

    // The editor's wrappers on <project>/disc.json.
    CHECK(editor::loadDiscSettings({}).volume.empty());
    CHECK(!editor::saveDiscSettings({}, s));
    CHECK(editor::loadDiscSettings(dir).licence == "lic/system.sys");
    splash::DiscSettings next;
    next.licence = "psxsplash";
    CHECK(editor::saveDiscSettings(dir, next));
    back = splash::readDiscSettings(dir / "disc.json");
    CHECK(back.volume.empty() && back.licence == "psxsplash");

    // Boot logo: on unless the file says false; written only when off.
    CHECK(back.bootLogo && splash::DiscSettings().bootLogo);
    CHECK(splash::readDiscSettings(dir / "missing.json").bootLogo);
    std::ofstream(dir / "logo.json", std::ios::binary) << R"({"volume": "", "licence": "", "bootLogo": "no"})";
    CHECK(splash::readDiscSettings(dir / "logo.json").bootLogo);
    std::ofstream(dir / "logo.json", std::ios::binary | std::ios::trunc) << R"({"bootLogo": false})";
    CHECK(!splash::readDiscSettings(dir / "logo.json").bootLogo);
    next.bootLogo = false;
    next.volume = "LOGOLESS";
    CHECK(editor::saveDiscSettings(dir, next));
    back = editor::loadDiscSettings(dir);
    CHECK(!back.bootLogo && back.volume == "LOGOLESS" && back.licence == "psxsplash");
    {
        std::ifstream in(dir / "disc.json");
        const std::string text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
        CHECK(text.find("\"bootLogo\": false") != std::string::npos);
    }
    next.bootLogo = true;
    CHECK(editor::saveDiscSettings(dir, next));
    {
        std::ifstream in(dir / "disc.json");
        const std::string text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
        CHECK(text.find("bootLogo") == std::string::npos);
    }
    CHECK(editor::loadDiscSettings(dir).bootLogo);
}

// Sectors 0-15 of the written image: unchanged without a licence, the
// licence then blank Form 2 with one.
// The software boot screen (licencesim.hh). The stock logo's counts and box
// are the real BIOS's: its capture (pcsx-redux, SCPH-5501) of this licence
// matches the simulation pixel for pixel on the logo's even rows.
void testLicenceSim() {
    std::string error;
    const std::vector<splash::LicenceSector> ps = splash::parseLicence(splash::psxsplashLicence(), error);
    std::vector<uint8_t> rgb;
    splash::LicenceSimStats st;
    CHECK(splash::simulateLicence(ps, rgb, error, {}, &st));
    CHECK(rgb.size() == size_t(640) * 480 * 3);
    CHECK(st.trianglesTotal == 256);
    CHECK(st.trianglesDrawn == 173);  // NCLIP drops the back faces
    CHECK(st.x0 == 248 && st.x1 == 396 && st.y0 == 26 && st.y1 == 245);
    auto px = [&](int x, int y) {
        return std::array<int, 3>{rgb[(size_t(y) * 640 + x) * 3], rgb[(size_t(y) * 640 + x) * 3 + 1],
                                  rgb[(size_t(y) * 640 + x) * 3 + 2]};
    };
    auto black = [&](int x, int y) { return px(x, y) == std::array<int, 3>{0, 0, 0}; };
    CHECK(black(5, 5) && black(630, 470) && black(214, 20));
    CHECK(px(320, 150)[0] > 100 && px(320, 150)[1] < 40 && px(320, 150)[2] < 40);  // the S's face, dark red
    CHECK(px(320, 60)[0] > 200 && px(320, 60)[1] > 200 && px(320, 60)[2] > 200);   // the word PSX, white
    // No fonts: the logo alone; the text band stays black.
    bool textBand = false;
    for (int y = 330; y < 410 && !textBand; y++)
        for (int x = 100; x < 560; x++) textBand = textBand || !black(x, y);
    CHECK(!textBand);
    CHECK(std::string(splash::licenceSimRegionLine(splash::LicenceRegion::Japan)) == "SCEI");
    CHECK(std::string(splash::licenceSimRegionLine(splash::LicenceRegion::America)) == "SCEA");
    CHECK(std::string(splash::licenceSimRegionLine(splash::LicenceRegion::Europe)) == "SCEE");

    // With the editor's fonts: the text lines, the wordmark and the drive line
    // in the BIOS's text grey (22/31 of white at most), the logo unchanged.
    splash::LicenceSimOptions opt;
    opt.fontDir = std::filesystem::path(SPLASHEDIT_SOURCE_DIR) / "assets" / "fonts";
    std::vector<uint8_t> withText;
    CHECK(splash::simulateLicence(ps, withText, error, opt));
    auto inked = [&](const std::vector<uint8_t>& img, int x0, int y0, int x1, int y1) {
        int n = 0, top = 0;
        for (int y = y0; y < y1; y++)
            for (int x = x0; x < x1; x++) {
                const uint8_t* q = &img[(size_t(y) * 640 + x) * 3];
                n += q[0] != 0;
                top = std::max<int>(top, q[0]);
                if (q[0] != q[1] || q[1] != q[2]) return -1;  // grey only
            }
        return top <= 22 * 255 / 31 ? n : -2;
    };
    CHECK(inked(withText, 200, 330, 460, 350) > 100);  // "Created with" (chars 0-31)
    CHECK(inked(withText, 220, 270, 440, 310) > 300);  // PlayStation
    CHECK(inked(withText, 280, 390, 360, 410) > 40);   // SCEI (a Japan layout)
    CHECK(inked(withText, 470, 350, 600, 370) == 0);   // no chars 64+ in a Japan layout
    CHECK(std::equal(withText.begin(), withText.begin() + 640 * 3 * 266, rgb.begin()));

    // A western layout's chars 64+ ("  ica ", 6) drawn around (530, 360); the
    // drive line follows the region asked for.
    std::vector<uint8_t> us;
    CHECK(splash::buildLicence(splash::licenceTmd(ps), "          Licensed  by",
                               "Sony Computer Entertainment Amer  ica ", us, error, splash::LicenceRegion::America));
    const std::vector<splash::LicenceSector> usSectors = splash::parseLicence(us, error);
    std::vector<uint8_t> usImg, euImg;
    CHECK(splash::simulateLicence(usSectors, usImg, error, opt));
    CHECK(inked(usImg, 490, 350, 580, 370) > 20);
    opt.region = int(splash::LicenceRegion::Europe);
    CHECK(splash::simulateLicence(usSectors, euImg, error, opt));
    CHECK(inked(euImg, 280, 390, 360, 410) > 40 && !std::equal(usImg.begin(), usImg.end(), euImg.begin()));

    // No licence or no logo: an error, no image.
    error.clear();
    CHECK(!splash::simulateLicence({}, rgb, error) && !error.empty());
    std::vector<splash::LicenceSector> noLogo = ps;
    std::memset(noLogo[5].data, 0, 2048);
    error.clear();
    CHECK(!splash::simulateLicence(noLogo, rgb, error) && error.rfind("TMD:", 0) == 0);
}

namespace lictmdtest {

// Axis-aligned boxes in .mesh space (Y up), every triangle wound as the
// importer winds an outward face: cross(b - a, c - a) points out.
void addBox(splash::Mesh& m, splash::Vec3 lo, splash::Vec3 hi) {
    const int base = int(m.positions.size());
    for (int i = 0; i < 8; i++) {
        m.positions.push_back({i & 1 ? hi.x : lo.x, i & 2 ? hi.y : lo.y, i & 4 ? hi.z : lo.z});
        m.normals.push_back({0, 0, 0});
    }
    if (m.submeshes.empty()) m.submeshes.emplace_back();
    const splash::Vec3 mid = (lo + hi) * 0.5f;
    static const int quads[6][4] = {{0, 2, 3, 1}, {4, 5, 7, 6}, {0, 1, 5, 4}, {2, 6, 7, 3}, {0, 4, 6, 2}, {1, 3, 7, 5}};
    for (const auto& q : quads)
        for (const auto& t : {std::array<int, 3>{q[0], q[1], q[2]}, std::array<int, 3>{q[0], q[2], q[3]}}) {
            std::array<int, 3> v = {base + t[0], base + t[1], base + t[2]};
            const splash::Vec3 a = m.positions[size_t(v[0])], b = m.positions[size_t(v[1])],
                               c = m.positions[size_t(v[2])];
            if (splash::dot(splash::cross(b - a, c - a), (a + b + c) / 3 - mid) < 0) std::swap(v[1], v[2]);
            m.submeshes[0].insert(m.submeshes[0].end(), v.begin(), v.end());
        }
}

// The licence screen of a TMD, logo only.
struct Render {
    std::vector<uint8_t> rgb;
    splash::LicenceSimStats st;
    bool ok = false;
};
Render render(const std::vector<uint8_t>& tmd) {
    Render r;
    std::vector<uint8_t> lic;
    std::string error;
    if (!splash::buildLicence(tmd, "A", "B", lic, error)) return r;
    const std::vector<splash::LicenceSector> sectors = splash::parseLicence(lic, error);
    r.ok = splash::simulateLicence(sectors, r.rgb, error, {}, &r.st);
    return r;
}

// Lit pixels of `r` in [x0, x1) x [y0, y1).
int lit(const Render& r, int x0, int y0, int x1, int y1) {
    int n = 0;
    for (int y = y0; y < y1; y++)
        for (int x = x0; x < x1; x++) {
            const uint8_t* q = &r.rgb[(size_t(y) * 640 + x) * 3];
            n += (q[0] | q[1] | q[2]) != 0;
        }
    return n;
}

}  // namespace lictmdtest

// Models into licence logos (licencetmd.hh), checked through the simulated
// boot screen: in the stock logo's box, upright, not mirrored, outward faces
// kept by the shell's NCLIP, inside 14336 bytes, coloured by the material.
void testLicenceTmd() {
    using namespace lictmdtest;
    const std::vector<splash::Material> white = {splash::Material{}};
    std::vector<uint8_t> tmd;
    splash::LicenceTmdReport rep;
    std::string error;

    // A closed unit cube: all 12 triangles in, only the near faces drawn, the
    // drawn box inside the stock logo's (x 214..422, y 65..263) and filling it.
    splash::Mesh cube;
    addBox(cube, {-0.5f, -0.5f, -0.5f}, {0.5f, 0.5f, 0.5f});
    CHECK(splash::meshToLicenceTmd(cube, white, {}, {}, tmd, rep, error));
    const splash::TmdCheck c = splash::checkLicenceTmd(tmd);
    CHECK(c.ok && c.triangles == 12 && rep.trianglesIn == 12 && rep.trianglesOut == 12 && !rep.simplified);
    CHECK(rep.bytes == tmd.size() && tmd.size() == 40 + 8 * 8 + 8 * 6 + 16 * 12);
    Render r = render(tmd);
    CHECK(r.ok && r.st.trianglesTotal == 12);
    CHECK(r.st.trianglesDrawn > 1 && r.st.trianglesDrawn < 11);
    CHECK(r.st.trianglesDrawn <= 6);  // at most three faces of a cube face a point outside it; reversed winding draws 8
    CHECK(r.st.x0 >= 214 && r.st.x1 <= 422 && r.st.y0 >= 65 && r.st.y1 <= 263);
    CHECK(r.st.x1 - r.st.x0 >= 0.6 * 208 || r.st.y1 - r.st.y0 >= 0.6 * 198);
    std::printf("licencetmd cube: %d of 12 drawn, box x %d..%d y %d..%d\n", r.st.trianglesDrawn, r.st.x0, r.st.x1,
                r.st.y0, r.st.y1);
    // Half the size: half the box, still centred on it.
    splash::LicenceTmdOptions half;
    half.size = 0.5f;
    CHECK(splash::meshToLicenceTmd(cube, white, {}, half, tmd, rep, error));
    Render h = render(tmd);
    CHECK(h.ok && h.st.y1 - h.st.y0 < (r.st.y1 - r.st.y0) * 0.6 && std::abs((h.st.x0 + h.st.x1) / 2 - 318) <= 4 &&
          std::abs((h.st.y0 + h.st.y1) / 2 - 164) <= 4);

    // An L seen from its front (+Z; the .mesh's X is the file's mirrored, so
    // the foot's right is -X here): a tall bar on the left, a short foot on the
    // right at the bottom. More lit below than above on the right (a vertical
    // flip puts the foot at the top), and more on the left than the right in
    // the top half (a mirror puts the bar on the right).
    splash::Mesh ell;
    addBox(ell, {0, 0, 0}, {1, 3, 1});
    addBox(ell, {-1.4f, 0, 0}, {0, 0.8f, 1});
    CHECK(splash::meshToLicenceTmd(ell, white, {}, {}, tmd, rep, error));
    r = render(tmd);
    const int mx = (r.st.x0 + r.st.x1) / 2, my = (r.st.y0 + r.st.y1) / 2;
    const int bottomRight = lit(r, mx, my, r.st.x1 + 1, r.st.y1 + 1), topRight = lit(r, mx, r.st.y0, r.st.x1 + 1, my);
    const int topLeft = lit(r, r.st.x0, r.st.y0, mx, my);
    std::printf("licencetmd L: bottom right %d, top right %d, top left %d\n", bottomRight, topRight, topLeft);
    CHECK(r.ok && bottomRight > topRight);
    CHECK(topLeft > topRight);

    // About 5000 triangles: simplified into 14336 bytes.
    splash::Mesh sphere;
    sphere.submeshes.emplace_back();
    const int stacks = 50, slices = 51;
    sphere.positions.push_back({0, 1, 0});
    for (int i = 1; i < stacks; i++)
        for (int j = 0; j < slices; j++) {
            const float th = editor::kPi * float(i) / stacks, ph = 2 * editor::kPi * float(j) / slices;
            sphere.positions.push_back({std::sin(th) * std::cos(ph), std::cos(th), std::sin(th) * std::sin(ph)});
        }
    sphere.positions.push_back({0, -1, 0});
    sphere.normals = sphere.positions;
    const int south = int(sphere.positions.size()) - 1;
    auto ring = [&](int i, int j) { return 1 + (i - 1) * slices + (j % slices); };
    auto tri = [&](int a, int b, int c2) {
        const splash::Vec3 pa = sphere.positions[size_t(a)], pb = sphere.positions[size_t(b)],
                           pc = sphere.positions[size_t(c2)];
        if (splash::dot(splash::cross(pb - pa, pc - pa), pa + pb + pc) < 0) std::swap(b, c2);
        sphere.submeshes[0].insert(sphere.submeshes[0].end(), {a, b, c2});
    };
    for (int j = 0; j < slices; j++) {
        tri(0, ring(1, j), ring(1, j + 1));
        tri(south, ring(stacks - 1, j), ring(stacks - 1, j + 1));
        for (int i = 1; i + 1 < stacks; i++) {
            tri(ring(i, j), ring(i + 1, j), ring(i + 1, j + 1));
            tri(ring(i, j), ring(i + 1, j + 1), ring(i, j + 1));
        }
    }
    CHECK(sphere.submeshes[0].size() / 3 == 4998);
    const auto t0 = std::chrono::steady_clock::now();
    CHECK(splash::meshToLicenceTmd(sphere, white, {}, {}, tmd, rep, error));
    const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
    std::printf("licencetmd sphere: %d -> %d triangles, %zu bytes, %.1f ms\n", rep.trianglesIn, rep.trianglesOut,
                rep.bytes, ms);
    CHECK(rep.trianglesIn == 4998 && rep.simplified && tmd.size() <= 14336 && splash::checkLicenceTmd(tmd).ok);
    CHECK(rep.trianglesOut == splash::checkLicenceTmd(tmd).triangles && rep.trianglesOut > 100);
    // Still the whole sphere: about as wide as tall, centred on the box.
    r = render(tmd);
    CHECK(r.ok && r.st.x1 - r.st.x0 > 150 && r.st.y1 - r.st.y0 > 150 && std::abs((r.st.x0 + r.st.x1) / 2 - 318) <= 4);
    splash::LicenceTmdOptions capped;
    capped.maxTriangles = 200;
    CHECK(splash::meshToLicenceTmd(sphere, white, {}, capped, tmd, rep, error) && rep.trianglesOut <= 200);

    // A red material: red logo pixels.
    std::vector<splash::Material> red(1);
    red[0].color = {1, 0, 0, 1};
    CHECK(splash::meshToLicenceTmd(cube, red, {}, {}, tmd, rep, error));
    r = render(tmd);
    long sum[3] = {0, 0, 0};
    for (size_t i = 0; i < r.rgb.size(); i++) sum[i % 3] += r.rgb[i];
    CHECK(r.ok && sum[0] > 0 && sum[0] >= 2 * sum[1] && sum[0] >= 2 * sum[2]);

    // Nothing to draw: an error.
    error.clear();
    CHECK(!splash::meshToLicenceTmd(splash::Mesh{}, white, {}, {}, tmd, rep, error) && !error.empty());
}

void testDiscLicenceImage() {
    using namespace disctest;
    const fs::path dir = g_outDir / "disclicence";
    fs::remove_all(dir);
    fs::create_directories(dir);
    const char* cnf = "BOOT = cdrom:\\PSX.EXE;1\r\n";
    std::vector<splash::DiscFile> files = {{"SYSTEM.CNF", std::vector<uint8_t>(cnf, cnf + std::strlen(cnf))}};

    // No licence: the bytes the writer has always put there (FNV-1a of
    // sectors 0-15 from the writer before licences, commit 61fba34).
    splash::writeDiscImage(files, "PLAIN", dir / "plain.bin");
    std::vector<uint8_t> plain = bytesOf(dir / "plain.bin");
    CHECK(plain.size() >= 16 * 2352 && fnv(plain.data(), 16 * 2352) == 0x618f843db4644257ull);

    std::string error;
    std::vector<splash::LicenceSector> lic = splash::resolveLicence("psxsplash", {}, error);
    splash::writeDiscImage(files, "LIC", dir / "lic.bin", lic);
    std::vector<uint8_t> bin = bytesOf(dir / "lic.bin");
    CHECK(bin.size() == plain.size());
    if (bin.size() < 18 * 2352) return;
    // LBA 0-11: Form 1 of the file's data with its 00 00 08 00 subheader.
    const std::vector<uint8_t>& file = splash::psxsplashLicence();
    uint8_t want[2352];
    bool form1 = true;
    for (uint32_t lba = 0; lba < 12; lba++) {
        splash::encodeForm1(want, lba, file.data() + lba * 2336 + 8, 0x08);
        form1 = form1 && std::memcmp(rawSector(bin, lba), want, 2352) == 0;
    }
    CHECK(form1);
    const std::string text(reinterpret_cast<const char*>(rawSector(bin, 4) + 24), 64);
    CHECK(text.find("Created wit") != std::string::npos && text.find("psxsplash") != std::string::npos);
    // LBA 12-15: blank Form 2, subheader 00 00 20 00 x2, EDC at 2348.
    const uint8_t sub2[8] = {0, 0, 0x20, 0, 0, 0, 0x20, 0};
    for (uint32_t lba = 12; lba < 16; lba++) {
        const uint8_t* s = rawSector(bin, lba);
        CHECK(s[16 + 2] == 0x20);
        CHECK(std::memcmp(s + 16, sub2, 8) == 0);
        CHECK(std::all_of(s + 24, s + 2348, [](uint8_t v) { return v == 0; }));
        CHECK(s[2348] | s[2349] | s[2350] | s[2351]);
        splash::encodeForm2(want, lba, nullptr, 0x20);
        CHECK(std::memcmp(s, want, 2352) == 0);
    }
    // From LBA 16 on the image is the one without a licence (dates aside).
    CHECK(std::memcmp(rawSector(bin, 17), rawSector(plain, 17), 2352) == 0);

    // A 16-sector licence fills 12-15 from the file, its Form 2 sector as Form 2.
    std::vector<uint8_t> f16 = fixtures()[3];
    const uint8_t xa[8] = {1, 0, 0x24, 0, 1, 0, 0x24, 0};
    std::memcpy(&f16[13 * 2336], xa, 8);
    std::vector<splash::LicenceSector> l16 = splash::parseLicence(f16, error);
    splash::writeDiscImage(files, "LIC", dir / "lic16.bin", l16);
    std::vector<uint8_t> b16 = bytesOf(dir / "lic16.bin");
    if (b16.size() < 16 * 2352) return;
    splash::encodeForm1(want, 12, file.data() + 8, 0x08);
    CHECK(std::memcmp(rawSector(b16, 12), want, 2352) == 0);
    CHECK(std::memcmp(rawSector(b16, 13) + 16, xa, 8) == 0);
    CHECK(std::memcmp(rawSector(b16, 13) + 24, file.data() + 1 * 2336 + 8, 2048) == 0);
    // Form 2: no ECC, so the EDC sits at 2348 and Form 1's EDC slot is data.
    CHECK(std::all_of(rawSector(b16, 13) + 24 + 2048, rawSector(b16, 13) + 2348, [](uint8_t v) { return v == 0; }));
    CHECK(rawSector(b16, 13)[2348] | rawSector(b16, 13)[2349] | rawSector(b16, 13)[2350] | rawSector(b16, 13)[2351]);

    // The boot screen preview's disc: the licence as an exported disc has it,
    // and an empty root (no SYSTEM.CNF), volume LICENCE.
    splash::writeLicenceImage(lic, dir / "preview.bin");
    std::vector<uint8_t> pv = bytesOf(dir / "preview.bin");
    CHECK(fs::exists(dir / "preview.cue"));
    if (pv.size() < 19 * 2352) return;
    CHECK(std::memcmp(pv.data(), bin.data(), 12 * 2352) == 0);
    CHECK(std::string(reinterpret_cast<const char*>(rawSector(pv, 16) + 24 + 1), 5) == "CD001");
    CHECK(std::string(reinterpret_cast<const char*>(rawSector(pv, 16) + 24 + 40), 8) == "LICENCE ");
    const uint8_t* rootRec = rawSector(pv, 16) + 24 + 156;
    const uint32_t rootLba = rootRec[2] | rootRec[3] << 8 | rootRec[4] << 16 | uint32_t(rootRec[5]) << 24;
    CHECK(rootLba < pv.size() / 2352);
    if (rootLba >= pv.size() / 2352) return;
    // The root holds "." and ".." only.
    const uint8_t* rd = rawSector(pv, rootLba) + 24;
    int records = 0;
    for (size_t at = 0; at < 2048 && rd[at];) records++, at += rd[at];
    CHECK(records == 2);
    const std::string all(pv.begin(), pv.end());
    CHECK(all.find("SYSTEM.CNF") == std::string::npos && all.find("PSX.EXE") == std::string::npos);
}

// The boot screen preview's BIOS check, screenshot decoding and capture files.
void testLicencePreview() {
    using namespace disctest;
    const fs::path dir = g_outDir / "licencepreview";
    fs::remove_all(dir);
    fs::create_directories(dir);
    CHECK(editor::licencePreviewBiosError({}) == "no BIOS is set");
    CHECK(editor::licencePreviewBiosError(dir / "gone.bin") == "gone.bin is not there");
    std::vector<uint8_t> bios(512 * 1024, 0);
    const char* sony = "Sony Computer Entertainment Inc.";
    std::memcpy(bios.data() + 0x108, sony, std::strlen(sony));
    writeBytes(dir / "sony.bin", bios);
    CHECK(editor::licencePreviewBiosError(dir / "sony.bin").empty());
    const char open[] = "PS-X Realtime Kernel OpenBios - build id %s.\0OpenBIOS";
    std::memcpy(bios.data() + 0x7f000, open, sizeof open);
    writeBytes(dir / "openbios.bin", bios);
    CHECK(editor::licencePreviewBiosError(dir / "openbios.bin") == "openbios.bin is OpenBIOS");

    // 16-bit 1555: red in the low bits; 24-bit: bytes as they are.
    const std::vector<uint8_t> w16 = {0x1f, 0x00, 0xe0, 0x03, 0x00, 0x7c, 0x10, 0x84};
    const std::vector<uint8_t> want16 = {255, 0, 0, 255, 0, 255, 0, 255, 0, 0, 255, 255, 131, 0, 8, 255};
    CHECK(editor::decodeScreenshot(w16, 2, 2) == want16);
    CHECK(editor::decodeScreenshot(w16, 4, 1) == want16);
    const std::vector<uint8_t> w24 = {1, 2, 3, 4, 5, 6};
    CHECK(editor::decodeScreenshot(w24, 2, 1) == std::vector<uint8_t>({1, 2, 3, 255, 4, 5, 6, 255}));
    CHECK(editor::decodeScreenshot(w24, 2, 2).empty() && editor::decodeScreenshot({}, 0, 0).empty());

    editor::LicencePreview p;
    std::string error;
    CHECK(!editor::readLicencePreview(dir, p, error) && error == "no screenshot was written");
    writeBytes(dir / "preview.err", {'n', 'o', ' ', 'g', 'p', 'u'});
    CHECK(!editor::readLicencePreview(dir, p, error) && error == "no gpu");
    std::ofstream(dir / "preview.txt", std::ios::binary) << "2 2 16\n";
    writeBytes(dir / "preview.raw", w16);
    CHECK(editor::readLicencePreview(dir, p, error) && p.width == 2 && p.height == 2 && p.rgba == want16);
    std::ofstream(dir / "preview.txt", std::ios::binary) << "3 3 16\n";
    CHECK(!editor::readLicencePreview(dir, p, error) && error == "preview.raw is 8 bytes, not 3 x 3 pixels");
}

// exportDisc with disc settings: volume override, licence, a bad licence.
void testDiscExportSettings() {
    using namespace disctest;
    const fs::path project = fs::path(SPLASHEDIT_SOURCE_DIR) / "examples" / "courtyard";
    const fs::path dir = g_outDir / "discexport";
    fs::remove_all(dir);
    fs::create_directories(dir);
    writeBytes(dir / "cd.ps-exe", cdEngine());
    splash::Scene scene = splash::loadScene(project / "courtyard.scene");

    auto volumeOf = [](const std::vector<uint8_t>& b) {
        return b.size() < 17 * 2352 ? std::string()
                                    : std::string(reinterpret_cast<const char*>(rawSector(b, 16) + 24 + 40), 32);
    };
    splash::DiscSettings none;
    none.licence = "none";
    splash::DiscResult plain =
        splash::exportDisc(scene, project, dir / "cd.ps-exe", dir / "plain.bin", "courtyard", {}, none);
    CHECK(plain.exported.ok());
    // The engine it read rides on the stats: the meter's capacity is its own.
    CHECK(plain.exported.stats.engine.kind == splash::EngineKind::Cdrom);
    CHECK(splash::ramBudget(plain.exported.stats).capacity == plain.exported.stats.engine.ramCapacity());
    std::vector<uint8_t> pb = bytesOf(dir / "plain.bin");
    CHECK(volumeOf(pb).rfind("COURTYARD ", 0) == 0);
    CHECK(pb.size() >= 16 * 2352 && fnv(pb.data(), 16 * 2352) == 0x618f843db4644257ull);

    // The default settings write the psxsplash licence.
    splash::DiscResult def = splash::exportDisc(scene, project, dir / "cd.ps-exe", dir / "default.bin", "courtyard");
    CHECK(def.exported.ok());
    std::vector<uint8_t> db = bytesOf(dir / "default.bin");
    CHECK(db.size() == pb.size() && db.size() >= 16 * 2352 &&
          std::string(reinterpret_cast<const char*>(rawSector(db, 4) + 24), 64).find("Created wit") !=
              std::string::npos);

    splash::DiscSettings ds;
    ds.volume = "my game!";
    ds.licence = "psxsplash";
    splash::DiscResult r = splash::exportDisc(scene, project, dir / "cd.ps-exe", dir / "lic.bin", "courtyard", {}, ds);
    CHECK(r.exported.ok());
    std::vector<uint8_t> b = bytesOf(dir / "lic.bin");
    CHECK(volumeOf(b) == "MYGAME" + std::string(26, ' '));
    CHECK(b.size() == pb.size());
    if (b.size() >= 16 * 2352) {
        CHECK(std::string(reinterpret_cast<const char*>(rawSector(b, 4) + 24), 64).find("Created wit") !=
              std::string::npos);
        CHECK(rawSector(b, 12)[16 + 2] == 0x20 && rawSector(b, 15)[16 + 2] == 0x20);
    }
    // A volume with nothing usable in it falls back to the title.
    ds.volume = "!!";
    splash::exportDisc(scene, project, dir / "cd.ps-exe", dir / "fallback.bin", "courtyard", {}, ds);
    CHECK(volumeOf(bytesOf(dir / "fallback.bin")).rfind("COURTYARD ", 0) == 0);

    // A bad licence is an error and writes no image.
    writeBytes(dir / "short.dat", std::vector<uint8_t>(1000, 0));
    ds.licence = (dir / "short.dat").string();
    splash::DiscResult bad =
        splash::exportDisc(scene, project, dir / "cd.ps-exe", dir / "bad.bin", "courtyard", {}, ds);
    CHECK(!bad.exported.ok() && !fs::exists(dir / "bad.bin"));
    CHECK(!bad.exported.errors.empty() && bad.exported.errors[0].find("1000") != std::string::npos);
}

// Which psxsplash build an exe is, from the loader's strings: the archive
// loader first (it also carries the PCdrv names), then PCdrv, and anything
// else that is a PS-X EXE of at least one sector is taken as CD-ROM.
void testEngineKind() {
    using splash::EngineKind;
    auto exe = [](const std::string& body, size_t size = 4096) {
        std::vector<uint8_t> v(size, 0);
        std::memcpy(v.data(), "PS-X EXE", 8);
        std::memcpy(v.data() + 16, body.data(), body.size());
        return v;
    };
    CHECK(splash::engineInfo(exe("")).kind == EngineKind::Cdrom);  // no loader string at all
    CHECK(splash::engineInfo(exe("SCENE%d/SCENE_%d.SPK;1")).kind == EngineKind::Cdrom);
    CHECK(splash::engineInfo(exe("scene_%d.splashpack")).kind == EngineKind::Pcdrv);
    CHECK(splash::engineInfo(exe("FileLoader: archive of")).kind == EngineKind::Archive);
    CHECK(splash::engineInfo(exe(std::string("scene_%d.splashpack\0FileLoader: archive of", 42))).kind ==
          EngineKind::Archive);
    CHECK(splash::engineInfo(exe(std::string("FileLoader: archive of\0scene_%d.splashpack", 42))).kind ==
          EngineKind::Archive);
    // A needle cut short, or spelled differently, is no match.
    CHECK(splash::engineInfo(exe("scene_%d.splashpac")).kind == EngineKind::Cdrom);
    CHECK(splash::engineInfo(exe("Scene_%d.splashpack")).kind == EngineKind::Cdrom);
    CHECK(splash::engineInfo(exe("FileLoader: archive")).kind == EngineKind::Cdrom);

    // Found anywhere in the file, the last byte included.
    std::vector<uint8_t> tail(2048, 0);
    std::memcpy(tail.data(), "PS-X EXE", 8);
    const std::string pcdrv = "scene_%d.splashpack";
    std::memcpy(tail.data() + tail.size() - pcdrv.size(), pcdrv.data(), pcdrv.size());
    CHECK(splash::engineInfo(tail).kind == EngineKind::Pcdrv);
    tail.pop_back();  // 2047 bytes: too short to be an exe, whatever it holds
    CHECK(splash::engineInfo(tail).kind == EngineKind::NotExe);

    // Not a PS-X EXE: wrong magic, short, or empty.
    CHECK(splash::engineInfo(exe("", 2048)).kind == EngineKind::Cdrom);
    CHECK(splash::engineInfo(exe("", 2047)).kind == EngineKind::NotExe);
    CHECK(splash::engineInfo(std::vector<uint8_t>{}).kind == EngineKind::NotExe);
    std::vector<uint8_t> elf = exe("scene_%d.splashpack");
    std::memcpy(elf.data(),
                "\x7f"
                "ELF",
                4);
    CHECK(splash::engineInfo(elf).kind == EngineKind::NotExe);
    std::vector<uint8_t> lower = exe("FileLoader: archive of");
    lower[0] = 'p';
    CHECK(splash::engineInfo(lower).kind == EngineKind::NotExe);
}

// What else the engine's bytes say, and where EngineInfo travels: the disc
// export stamps the engine it read on its stats, and the RAM meter's capacity
// is that engine's. An engine that does not say its own heap gets the
// bundled one's.
void testEngineInfo() {
    namespace fs = std::filesystem;
    using splash::EngineInfo;
    auto exe = [](const std::string& body) {
        std::vector<uint8_t> v(4096, 0);
        std::memcpy(v.data(), "PS-X EXE", 8);
        std::memcpy(v.data() + 16, body.data(), body.size());
        return v;
    };
    const EngineInfo none = splash::engineInfo(exe(""));
    CHECK(!none.pcdrvNet && !none.newestSplashpack && !none.readSpeedTag);
    CHECK(none.heapStart == splash::kEngineHeapStart && none.heapTop == splash::kEngineHeapTop);
    CHECK(none.ramCapacity() == splash::kEngineRamCapacity);
    CHECK(EngineInfo{}.ramCapacity() == splash::kEngineRamCapacity && EngineInfo{}.kind == splash::EngineKind::NotExe);

    const std::string nul(1, '\0');
    const std::string body = "CDRomDevice" + nul + "probe:net" + nul +
                             "Scene is newer than this engine (splashpack v31 newest)" + nul +
                             "psxsplash disc read speed 2";
    const EngineInfo all = splash::engineInfo(exe(body));
    CHECK(all.pcdrvNet && all.kind == splash::EngineKind::Cdrom);
    CHECK(all.newestSplashpack == 31);
    CHECK(all.readSpeedTag == size_t(16 + body.find("psxsplash disc read speed 2")));
    // Strings count in a file that is no exe; the kind does not.
    const EngineInfo shortOne = splash::engineInfo(std::vector<uint8_t>{'p', 'r', 'o', 'b', 'e', ':', 'n', 'e', 't'});
    CHECK(shortOne.pcdrvNet && shortOne.kind == splash::EngineKind::NotExe);

    // From a file, and a file that is not there.
    const fs::path dir = g_outDir / "engine-info";
    std::error_code ec;
    fs::remove_all(dir, ec);
    fs::create_directories(dir, ec);
    const std::vector<uint8_t> bytes = exe(body);
    std::ofstream(dir / "e.ps-exe", std::ios::binary)
        .write(reinterpret_cast<const char*>(bytes.data()), std::streamsize(bytes.size()));
    const EngineInfo fromFile = splash::engineInfo(dir / "e.ps-exe");
    CHECK(fromFile.kind == splash::EngineKind::Cdrom && fromFile.pcdrvNet && fromFile.newestSplashpack == 31);
    const EngineInfo missing = splash::engineInfo(dir / "missing.ps-exe");
    CHECK(missing.kind == splash::EngineKind::NotExe && !missing.pcdrvNet &&
          missing.ramCapacity() == splash::kEngineRamCapacity);

    // The RAM meter's capacity is the engine's on the stats.
    splash::ExportStats s;
    CHECK(splash::ramBudget(s).capacity == splash::kEngineRamCapacity);
    s.engine.heapStart = splash::kEngineHeapStart + 0x10000;
    CHECK(splash::ramBudget(s).capacity == splash::kEngineRamCapacity - 0x10000);
    s.engine.heapStart = splash::kEngineHeapTop + 8;  // nothing left: Budget's least capacity, not a wrap
    CHECK(splash::ramBudget(s).capacity == 1);
}

TEST(Disc, testDiscLicenceParse) { testDiscLicenceParse(); }
TEST(Disc, testDiscLicenceBuild) { testDiscLicenceBuild(); }
TEST(Disc, testDiscLicenceRegion) { testDiscLicenceRegion(); }
TEST(Disc, testDiscSettings) { testDiscSettings(); }
TEST(Disc, testDiscLicenceImage) { testDiscLicenceImage(); }
TEST(Disc, testLicenceSim) { testLicenceSim(); }
TEST(Disc, testLicenceTmd) { testLicenceTmd(); }
TEST(Disc, testLicencePreview) { testLicencePreview(); }
TEST(Disc, testDiscExportSettings) { testDiscExportSettings(); }
TEST(Disc, testEngineKind) { testEngineKind(); }
TEST(Disc, testEngineInfo) { testEngineInfo(); }
