#pragma once

#include <filesystem>
#include <string>
#include <vector>

#include "splashpack.hh"

namespace cli {

// Prints the usage text to stderr and returns 2.
int usage();

// "render buffers: scene 0 raised to ..." when a build raised the boot scene's buffers.
void printRaised(const splash::ExportStats& st);

// Loads each scene file in `paths` into `scenes` and its name (the file's
// stem) into `names`. False, with the error printed, at the first that fails.
bool loadScenes(const std::vector<std::string>& paths, std::vector<splash::Scene>& scenes,
                std::vector<std::string>& names);

// The folder this program is in. In its own file so windows.h stays out of the others.
std::filesystem::path selfDir(const char* argv0);

}  // namespace cli
