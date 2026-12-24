#include "editor/licences.hh"

namespace editor {

namespace {
#include "licences.inc"
}  // namespace

std::span<const LicenceEntry> licences() { return std::span<const LicenceEntry>(kLicences); }

}  // namespace editor
