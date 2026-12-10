#pragma once

#include <filesystem>

#include "splashpack.hh"

namespace cli {

// Prints the usage text to stderr and returns 2.
int usage();

// "render buffers: scene 0 raised to ..." when a build raised the boot scene's buffers.
void printRaised(const splash::ExportStats& st);

// The folder this program is in. In its own file so windows.h stays out of the others.
std::filesystem::path selfDir(const char* argv0);

}  // namespace cli
