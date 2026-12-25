#pragma once

// One function per splashpack-cli subcommand: argv[1] is the subcommand name,
// the return value is the process exit code.
namespace cli {

int cmdAudio(int argc, char** argv);
int cmdBlocks(int argc, char** argv);
int cmdBuild(int argc, char** argv);
int cmdDisc(int argc, char** argv);
int cmdExport(int argc, char** argv);
int cmdFont(int argc, char** argv);
int cmdGpudump(int argc, char** argv);
int cmdImport(int argc, char** argv);
int cmdImportClips(int argc, char** argv);
int cmdImportUnity(int argc, char** argv);
int cmdLicence(int argc, char** argv);
int cmdLuac(int argc, char** argv);
// player, or web with `web`: the same arguments but --redux-web for --redux.
int cmdPlayer(int argc, char** argv, bool web);
int cmdProjectFile(int argc, char** argv);
int cmdResave(int argc, char** argv);
int cmdTexstats(int argc, char** argv);

}  // namespace cli
