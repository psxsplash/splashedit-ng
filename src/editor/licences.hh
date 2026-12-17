// The third-party licence table: one entry per dependency or bundled component,
// its own licence text verbatim. Generated at build time from the entries in
// cmake/licences_list.cmake (cmake/GenerateLicences.cmake), so it cannot drift
// from what the build uses; the same texts are in THIRD_PARTY_LICENSES.txt.
#pragma once

#include <cstddef>
#include <span>
#include <string_view>

namespace editor {

struct LicenceEntry {
    const char* name;
    const char* url;
    const char* text;  // NUL-terminated, `size` bytes before the NUL
    size_t size;
    std::string_view view() const { return std::string_view(text, size); }
};

std::span<const LicenceEntry> licences();

}  // namespace editor
