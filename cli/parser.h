#pragma once

#include <string>

#include "args.hxx"

namespace cli {

// A subcommand's command line, read with args: declare the flags and positionals
// on `args`, then `if (const int rc = p.parse(argc, argv); rc >= 0) return rc;`.
// -h and --help are declared here.
class Parser {
  public:
    Parser(const std::string& command, const std::string& description);
    // Reads argv[2] on (argv[1] is the subcommand). Returns -1 to go on; 0 after
    // --help, with this command's help on stdout; 2, what usage() returns, when
    // the command line does not parse, with the error and the help on stderr.
    int parse(int argc, char** argv);

    args::ArgumentParser args;

  private:
    std::string command;
    args::HelpFlag help;
};

}  // namespace cli
