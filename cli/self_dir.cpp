#include <filesystem>

#include "common.h"

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#endif

namespace fs = std::filesystem;

namespace cli {

fs::path selfDir(const char* argv0) {
    std::error_code ec;
#if defined(_WIN32)
    (void)argv0;
    std::wstring w(32768, L'\0');
    const DWORD n = GetModuleFileNameW(nullptr, w.data(), DWORD(w.size()));
    if (n == 0 || n >= w.size()) return {};
    w.resize(n);
    return fs::path(w).parent_path();
#elif defined(__linux__)
    (void)argv0;
    const fs::path self = fs::read_symlink("/proc/self/exe", ec);
    return ec ? fs::path() : self.parent_path();
#else
    const fs::path self = fs::absolute(argv0, ec);
    return ec || !fs::path(argv0).has_parent_path() ? fs::path() : self.parent_path();
#endif
}

}  // namespace cli
