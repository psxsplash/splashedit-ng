#pragma once

#include "splashpack.hh"

namespace cli {

// Prints the usage text to stderr and returns 2.
int usage();

// "render buffers: scene 0 raised to ..." when a build raised the boot scene's buffers.
void printRaised(const splash::ExportStats& st);

}  // namespace cli
