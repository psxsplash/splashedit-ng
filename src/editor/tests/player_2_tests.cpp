#include "test_helpers.hh"

using namespace edtest;

namespace fs = std::filesystem;

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

#include "exe_icons.hh"

// splash::setExeIcon on a copy of the launcher: icon group 1 lists the 16, 32
// and 48 pixel images, the launcher's own icons gone and its manifest kept,
// the colours and the transparent texel as given.
void testPlayerExeIcon() {
    namespace fs = std::filesystem;
    const fs::path dir = g_outDir / "player-icon";
    fs::remove_all(dir);
    fs::create_directories(dir);
    const fs::path exe = dir / "My Game.exe";
    fs::copy_file(fs::path(SPLASHEDIT_PLAYER_LAUNCHER), exe);
    const ExeIcons before = exeIcons(exe.c_str());
    CHECK(before.icons > 3);
    std::vector<uint32_t> icon(256, 0xff00ff00u);
    icon[0] = 0xff0000ffu;  // red, 0xAABBGGRR
    icon[15] = 0;
    std::string error;
    CHECK(splash::setExeIcon(exe, icon, error) && error.empty());
    const ExeIcons got = exeIcons(exe.c_str());
    CHECK(got.sizes == std::vector<int>({16, 32, 48}) && got.icons == 3);
    CHECK(got.topLeft == 0xffff0000u && got.topRightClear);
    CHECK(got.manifest == before.manifest);
    CHECK(!splash::setExeIcon(exe, std::vector<uint32_t>(10), error) && error.find("16x16") != std::string::npos);

    // A project's own icon, bigger: 16, 32, 48 and 256, averaged down; and the
    // details, read back as Explorer reads them; the manifest kept.
    splash::ExeIcon big;
    big.size = 64;
    big.rgba.assign(64 * 64, 0xff00ff00u);
    for (int y = 0; y < 4; ++y)
        for (int x = 0; x < 4; ++x) big.rgba[size_t(y * 64 + x)] = 0xff0000ffu, big.rgba[size_t(y * 64 + 60 + x)] = 0;
    const splash::ExeDetails details{"My Caf\xc3\xa9", "My Game", "Co", "1.2.3", "(c) 2026"};
    CHECK(splash::setExeResources(exe, &big, &details, error) && error.empty());
    const ExeIcons got2 = exeIcons(exe.c_str());
    CHECK(got2.sizes == std::vector<int>({16, 32, 48, 256}) && got2.icons == 4);
    CHECK(got2.topLeft == 0xffff0000u && got2.topRightClear && got2.manifest == before.manifest);
    auto versionString = [&](const wchar_t* key) -> std::wstring {
        DWORD h = 0;
        const DWORD n = GetFileVersionInfoSizeW(exe.c_str(), &h);
        std::vector<char> buf(n);
        if (!n || !GetFileVersionInfoW(exe.c_str(), 0, n, buf.data())) return L"<none>";
        if (!key) {
            VS_FIXEDFILEINFO* f = nullptr;
            UINT len = 0;
            if (!VerQueryValueW(buf.data(), L"\\", reinterpret_cast<void**>(&f), &len) || !f) return L"<none>";
            return std::to_wstring(f->dwFileVersionMS >> 16) + L"." + std::to_wstring(f->dwFileVersionMS & 0xffff) +
                   L"." + std::to_wstring(f->dwFileVersionLS >> 16) + L"." +
                   std::to_wstring(f->dwFileVersionLS & 0xffff);
        }
        void* v = nullptr;
        UINT len = 0;
        const std::wstring path = std::wstring(L"\\StringFileInfo\\040904b0\\") + key;
        if (!VerQueryValueW(buf.data(), path.c_str(), &v, &len) || !v) return L"<none>";
        return std::wstring(static_cast<const wchar_t*>(v));
    };
    CHECK(versionString(L"FileDescription") == L"My Caf\u00e9" && versionString(L"ProductName") == L"My Game");
    CHECK(versionString(L"CompanyName") == L"Co" && versionString(L"LegalCopyright") == L"(c) 2026");
    CHECK(versionString(L"FileVersion") == L"1.2.3" && versionString(L"OriginalFilename") == L"My Game.exe");
    CHECK(versionString(nullptr) == L"1.2.3.0");
    // Details alone: the icons stay, the old details go.
    const splash::ExeDetails other{"Second", "", "", "", ""};
    CHECK(splash::setExeResources(exe, nullptr, &other, error));
    CHECK(exeIcons(exe.c_str()).icons == 4 && versionString(L"FileDescription") == L"Second" &&
          versionString(L"CompanyName") == L"<none>");
}
#endif

#ifdef _WIN32
TEST(Player, testPlayerExeIcon) { testPlayerExeIcon(); }
#endif
