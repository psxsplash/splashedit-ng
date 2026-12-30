#include <algorithm>
#include <stdexcept>
#include <string_view>

#include "player.hh"

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#endif

#include "player/internal.hh"

namespace fs = std::filesystem;

namespace splash {

using namespace player_detail;

#ifdef _WIN32
namespace {

void put16(std::vector<uint8_t>& b, uint32_t v) {
    b.push_back(uint8_t(v));
    b.push_back(uint8_t(v >> 8));
}
void put32(std::vector<uint8_t>& b, uint32_t v) {
    put16(b, v & 0xffff);
    put16(b, v >> 16);
}

// One RT_ICON image, `n` pixels square: a BITMAPINFOHEADER (the height
// doubled for the mask), 32-bit BGRA rows bottom up, then the 1-bit AND mask.
// A 16x16 icon (the memory card's) is scaled nearest-neighbour, alpha below
// 128 transparent and the rest opaque; a bigger one as iconTexel scales it,
// its alpha kept.
std::vector<uint8_t> iconImage(const ExeIcon& ic, int n) {
    const bool hard = ic.size == 16;
    auto at = [&](int x, int y) { return iconTexel(ic, n, x, y); };
    std::vector<uint8_t> b;
    put32(b, 40);
    put32(b, uint32_t(n));
    put32(b, uint32_t(2 * n));
    put16(b, 1);
    put16(b, 32);
    for (int i = 0; i < 6; ++i) put32(b, 0);  // BI_RGB, no size, resolution or palette
    for (int y = n - 1; y >= 0; --y)
        for (int x = 0; x < n; ++x) {
            const uint32_t c = at(x, y);
            const uint32_t a = hard ? ((c >> 24) >= 128 ? 255 : 0) : c >> 24;
            b.push_back(a ? uint8_t(c >> 16) : 0);
            b.push_back(a ? uint8_t(c >> 8) : 0);
            b.push_back(a ? uint8_t(c) : 0);
            b.push_back(uint8_t(a));
        }
    const size_t stride = size_t(n + 31) / 32 * 4;
    for (int y = n - 1; y >= 0; --y) {
        std::vector<uint8_t> row(stride, 0);
        for (int x = 0; x < n; ++x)
            if ((at(x, y) >> 24) < 128) row[size_t(x / 8)] |= uint8_t(0x80 >> (x % 8));
        b.insert(b.end(), row.begin(), row.end());
    }
    return b;
}

// RT_ICON, RT_GROUP_ICON and RT_VERSION for the W functions (windows.h gives them as char*).
const LPCWSTR kRtIcon = MAKEINTRESOURCEW(3), kRtGroupIcon = MAKEINTRESOURCEW(14), kRtVersion = MAKEINTRESOURCEW(16);

// A resource id: a number, or a name.
struct ResId {
    WORD id = 0;
    std::wstring name;
    explicit ResId(LPCWSTR s) {
        if (IS_INTRESOURCE(s))
            id = WORD(reinterpret_cast<ULONG_PTR>(s));
        else
            name = s;
    }
    LPCWSTR get() const { return name.empty() ? MAKEINTRESOURCEW(id) : name.c_str(); }
};
// The resources a program keeps when its icons or details are replaced: all
// but those (`icons`, `version` say which go).
struct Kept {
    ResId type, name;
    WORD lang;
    std::vector<uint8_t> data;
};
struct KeptList {
    bool icons = false, version = false;
    std::vector<Kept> kept;
};
BOOL CALLBACK keptLanguage(HMODULE m, LPCWSTR type, LPCWSTR name, WORD lang, LONG_PTR p) {
    HRSRC r = FindResourceExW(m, type, name, lang);
    const auto* d = r ? static_cast<const uint8_t*>(LockResource(LoadResource(m, r))) : nullptr;
    if (d)
        reinterpret_cast<KeptList*>(p)->kept.push_back({ResId(type), ResId(name), lang, {d, d + SizeofResource(m, r)}});
    return TRUE;
}
BOOL CALLBACK keptName(HMODULE m, LPCWSTR type, LPWSTR name, LONG_PTR p) {
    EnumResourceLanguagesW(m, type, name, keptLanguage, p);
    return TRUE;
}
BOOL CALLBACK keptType(HMODULE m, LPWSTR type, LONG_PTR p) {
    const KeptList& k = *reinterpret_cast<KeptList*>(p);
    const bool goes = (k.icons && (type == kRtIcon || type == kRtGroupIcon)) || (k.version && type == kRtVersion);
    if (!goes) EnumResourceNamesW(m, type, keptName, p);
    return TRUE;
}

}  // namespace
#endif

bool setExeIcon(const fs::path& exe, const std::vector<uint32_t>& rgba16, std::string& error) {
    if (rgba16.size() != size_t(16 * 16)) {
        error = "the icon is not 16x16";
        return false;
    }
    const ExeIcon icon{16, rgba16};
    return setExeResources(exe, &icon, nullptr, error);
}

bool setExeResources(const fs::path& exe, const ExeIcon* icon, const ExeDetails* details, std::string& error) {
    error.clear();
    if (icon && (icon->size < 1 || icon->size > 4096 || icon->rgba.size() != size_t(icon->size) * size_t(icon->size))) {
        error = "the icon is not a square image";
        return false;
    }
#ifdef _WIN32
    // Every resource goes and all but the ones replaced come back, so none of
    // the stub's icons is left behind ours (deleting them one by one through
    // UpdateResourceW does nothing under Wine).
    KeptList kept;
    kept.icons = icon != nullptr;
    kept.version = details != nullptr;
    if (HMODULE m = LoadLibraryExW(exe.c_str(), nullptr, LOAD_LIBRARY_AS_DATAFILE)) {
        EnumResourceTypesW(m, keptType, reinterpret_cast<LONG_PTR>(&kept));
        FreeLibrary(m);
    } else {
        error = "cannot read " + utf8(exe) + " (error " + std::to_string(GetLastError()) + ")";
        return false;
    }
    HANDLE h = BeginUpdateResourceW(exe.c_str(), TRUE);
    if (!h) {
        error = "cannot change " + utf8(exe) + " (error " + std::to_string(GetLastError()) + ")";
        return false;
    }
    bool ok = true;
    for (Kept& k : kept.kept)
        ok = ok && UpdateResourceW(h, k.type.get(), k.name.get(), k.lang, k.data.data(), DWORD(k.data.size()));
    if (icon) {
        const WORD lang = MAKELANGID(LANG_NEUTRAL, SUBLANG_NEUTRAL);
        const std::vector<int> sizes =
            icon->size == 16 ? std::vector<int>{16, 32, 48} : std::vector<int>{16, 32, 48, 256};
        // GRPICONDIR then a GRPICONDIRENTRY per image, naming its RT_ICON id.
        std::vector<uint8_t> group;
        put16(group, 0);
        put16(group, 1);
        put16(group, uint32_t(sizes.size()));
        WORD id = 1;
        for (int n : sizes) {
            std::vector<uint8_t> image = iconImage(*icon, n);
            ok = ok && UpdateResourceW(h, kRtIcon, MAKEINTRESOURCEW(id), lang, image.data(), DWORD(image.size()));
            group.push_back(uint8_t(n & 0xff));  // 256 is 0
            group.push_back(uint8_t(n & 0xff));
            group.push_back(0);
            group.push_back(0);
            put16(group, 1);
            put16(group, 32);
            put32(group, uint32_t(image.size()));
            put16(group, id++);
        }
        ok = ok && UpdateResourceW(h, kRtGroupIcon, MAKEINTRESOURCEW(1), lang, group.data(), DWORD(group.size()));
    }
    if (details) {
        std::vector<uint8_t> v = versionResource(*details, utf8(exe.filename()));
        ok = ok && UpdateResourceW(h, kRtVersion, MAKEINTRESOURCEW(1), MAKELANGID(LANG_ENGLISH, SUBLANG_ENGLISH_US),
                                   v.data(), DWORD(v.size()));
    }
    const DWORD failed = ok ? 0 : GetLastError();
    if (!EndUpdateResourceW(h, ok ? FALSE : TRUE) || !ok) {
        error = "cannot set the icon and details of " + utf8(exe) + " (error " +
                std::to_string(ok ? GetLastError() : failed) + ")";
        return false;
    }
    return true;
#else
    (void)exe;
    (void)details;
    error = "a program's icon and details are set on Windows only";
    return false;
#endif
}

namespace {

// UTF-8 as UTF-16; a bad byte reads as U+FFFD.
std::u16string utf16(const std::string& s) {
    std::u16string out;
    for (size_t i = 0; i < s.size();) {
        const unsigned char c = static_cast<unsigned char>(s[i]);
        uint32_t cp = 0xfffd;
        size_t len = 1;
        if (c < 0x80)
            cp = c;
        else if ((c >> 5) == 6)
            cp = c & 0x1f, len = 2;
        else if ((c >> 4) == 14)
            cp = c & 0x0f, len = 3;
        else if ((c >> 3) == 30)
            cp = c & 0x07, len = 4;
        if (len > 1) {
            if (i + len > s.size()) len = 1, cp = 0xfffd;
            for (size_t k = 1; k < len; ++k) {
                const unsigned char d = static_cast<unsigned char>(s[i + k]);
                if ((d >> 6) != 2) {
                    len = k;
                    cp = 0xfffd;
                    break;
                }
                cp = cp << 6 | (d & 0x3f);
            }
        }
        i += len;
        if (cp >= 0x10000 && cp <= 0x10ffff) {
            cp -= 0x10000;
            out += char16_t(0xd800 + (cp >> 10));
            out += char16_t(0xdc00 + (cp & 0x3ff));
        } else {
            out += char16_t(cp > 0x10ffff ? 0xfffd : cp);
        }
    }
    return out;
}

// VS_VERSIONINFO's blocks: wLength, wValueLength, wType, the key (UTF-16,
// NUL-ended), padding to 32 bits, the value, the children; each block starts
// 32-bit aligned.
struct VersionWriter {
    std::vector<uint8_t> b;
    void align() {
        while (b.size() % 4) b.push_back(0);
    }
    void w16(uint32_t v) {
        b.push_back(uint8_t(v));
        b.push_back(uint8_t(v >> 8));
    }
    void w32(uint32_t v) {
        w16(v & 0xffff);
        w16(v >> 16);
    }
    void wstr(const std::u16string& s) {
        for (char16_t c : s) w16(c);
        w16(0);
    }
    size_t begin(const std::u16string& key, uint32_t valueLength, uint32_t type) {
        align();
        const size_t at = b.size();
        w16(0);
        w16(valueLength);
        w16(type);
        wstr(key);
        align();
        return at;
    }
    void end(size_t at) {
        const size_t len = b.size() - at;
        b[at] = uint8_t(len);
        b[at + 1] = uint8_t(len >> 8);
    }
};

// "1.2.3" as two DWORDs, 1.2 and 3.0; zeros when it is not up to four numbers below 65536.
void versionNumbers(const std::string& v, uint32_t& ms, uint32_t& ls) {
    ms = ls = 0;
    uint32_t n[4] = {0, 0, 0, 0};
    size_t i = 0, part = 0;
    if (v.empty()) return;
    while (true) {
        if (i >= v.size() || !std::isdigit(static_cast<unsigned char>(v[i]))) return;
        uint32_t x = 0;
        while (i < v.size() && std::isdigit(static_cast<unsigned char>(v[i]))) {
            x = x * 10 + uint32_t(v[i] - '0');
            if (x > 0xffff) return;
            ++i;
        }
        n[part++] = x;
        if (i == v.size()) break;
        if (v[i] != '.' || part == 4) return;
        ++i;
    }
    ms = n[0] << 16 | n[1];
    ls = n[2] << 16 | n[3];
}

}  // namespace

std::vector<uint8_t> versionResource(const ExeDetails& d, const std::string& exe) {
    VersionWriter w;
    uint32_t ms, ls;
    versionNumbers(d.version, ms, ls);
    const size_t root = w.begin(u"VS_VERSION_INFO", 52, 0);
    // VS_FIXEDFILEINFO: the signature, version 1.0, the file and product
    // versions, all flags valid and none set, VOS_NT_WINDOWS32, VFT_APP, no date.
    for (uint32_t v : {0xfeef04bdu, 0x00010000u, ms, ls, ms, ls, 0x3fu, 0u, 0x00040004u, 1u, 0u, 0u, 0u}) w.w32(v);
    const size_t sfi = w.begin(u"StringFileInfo", 0, 1);
    const size_t table = w.begin(u"040904b0", 0, 1);  // US English, Unicode
    const std::pair<const char16_t*, std::string> strings[] = {
        {u"CompanyName", d.company}, {u"FileDescription", d.description}, {u"FileVersion", d.version},
        {u"InternalName", exe},      {u"LegalCopyright", d.copyright},    {u"OriginalFilename", exe},
        {u"ProductName", d.product}, {u"ProductVersion", d.version},
    };
    for (const auto& [key, value] : strings) {
        if (value.empty()) continue;
        const std::u16string v = utf16(value);
        const size_t at = w.begin(key, uint32_t(v.size() + 1), 1);  // in WCHARs, the NUL counted
        w.wstr(v);
        w.end(at);
    }
    w.end(table);
    w.end(sfi);
    const size_t vfi = w.begin(u"VarFileInfo", 0, 1);
    const size_t var = w.begin(u"Translation", 4, 0);
    w.w16(0x0409);
    w.w16(1200);
    w.end(var);
    w.end(vfi);
    w.end(root);
    return w.b;
}

}  // namespace splash
