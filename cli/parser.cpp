#include <cstdio>
#include <sstream>
#include <vector>

#include "parser.h"

namespace cli {

Parser::Parser(const std::string& command, const std::string& description)
    : args(description), command(command), help(args, "help", "prints this help", {'h', "help"}) {
    args.Prog("splashpack-cli " + command);
    // A value is the next argument (-o out, --project dir), as before args: not -oout or --project=dir.
    args.SetArgumentSeparations(false, false, true, true);
}

int Parser::parse(int argc, char** argv) {
    try {
        args.ParseArgs(std::vector<std::string>(argv + 2, argv + argc));
        return -1;
    } catch (const args::Help&) {
        std::ostringstream text;
        args.Help(text);
        std::fputs(text.str().c_str(), stdout);
        return 0;
    } catch (const args::Error& e) {
        std::ostringstream text;
        args.Help(text);
        std::fprintf(stderr, "splashpack-cli %s: %s\n\n%s", command.c_str(), e.what(), text.str().c_str());
        return 2;
    }
}

}  // namespace cli
