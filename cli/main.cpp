// splashpack-cli: export a scene file to a splashpack without the editor.
#include <cstring>

#include "common.h"
#include "commands/commands.h"

int main(int argc, char** argv) {
    using namespace cli;
    if (argc >= 2 && std::strcmp(argv[1], "disc") == 0) return cmdDisc(argc, argv);
    if (argc >= 2 && std::strcmp(argv[1], "player") == 0) return cmdPlayer(argc, argv, false);
    if (argc >= 2 && std::strcmp(argv[1], "web") == 0) return cmdPlayer(argc, argv, true);
    if (argc >= 2 && std::strcmp(argv[1], "licence") == 0) return cmdLicence(argc, argv);
    if (argc >= 2 && std::strcmp(argv[1], "build") == 0) return cmdBuild(argc, argv);
    if (argc >= 2 && std::strcmp(argv[1], "font") == 0) return cmdFont(argc, argv);
    if (argc >= 2 && std::strcmp(argv[1], "texstats") == 0) return cmdTexstats(argc, argv);
    if (argc >= 2 && std::strcmp(argv[1], "gpudump") == 0) return cmdGpudump(argc, argv);
    if (argc >= 2 && std::strcmp(argv[1], "import") == 0) return cmdImport(argc, argv);
    if (argc >= 2 && std::strcmp(argv[1], "import-unity") == 0) return cmdImportUnity(argc, argv);
    if (argc >= 2 && std::strcmp(argv[1], "import-clips") == 0) return cmdImportClips(argc, argv);
    if (argc >= 2 && std::strcmp(argv[1], "project-file") == 0) return cmdProjectFile(argc, argv);
    if (argc >= 2 && std::strcmp(argv[1], "resave") == 0) return cmdResave(argc, argv);
    if (argc >= 2 && std::strcmp(argv[1], "audio") == 0) return cmdAudio(argc, argv);
    if (argc >= 2 && std::strcmp(argv[1], "luac") == 0) return cmdLuac(argc, argv);
    if (argc >= 2 && std::strcmp(argv[1], "blocks") == 0) return cmdBlocks(argc, argv);
    if (argc < 2 || std::strcmp(argv[1], "export") != 0) return usage();
    return cmdExport(argc, argv);
}
