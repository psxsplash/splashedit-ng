#include "project_file.hh"

#include <cstdio>
#include <filesystem>
#include <string>

#include "../common.h"
#include "../parser.h"
#include "commands.h"

namespace fs = std::filesystem;

namespace cli {

int cmdProjectFile(int argc, char** argv) {
    Parser p("project-file", "Gives a project a project file, <folder>.psxsplashproj, in place of scenes.list, disc.json, "
                             "vram.json and player.json.");
    args::Positional<std::string> dirArg(p.args, "dir", "the project's folder");
    if (const int rc = p.parse(argc, argv); rc >= 0) return rc;
    if (!dirArg) return usage();
    const fs::path dir = args::get(dirArg);
    std::error_code ec;
    if (!fs::is_directory(dir, ec)) {
        std::fprintf(stderr, "error: %s is not a folder\n", args::get(dirArg).c_str());
        return 1;
    }
    if (const std::string error = splash::createProjectFile(dir); !error.empty()) {
        std::fprintf(stderr, "error: %s\n", error.c_str());
        return 1;
    }
    std::printf("%s\n", splash::findProjectFile(dir).string().c_str());
    return 0;
}

}  // namespace cli
