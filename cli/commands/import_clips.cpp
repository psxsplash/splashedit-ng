#include <bit>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <exception>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <random>
#include <stdexcept>
#include <string>
#include <vector>

#include "audio.hh"
#include "blocks.hh"
#include "budget.hh"
#include "cli/common.h"
#include "cli/parser.h"
#include "commands.h"
#include "disc.hh"
#include "font.hh"
#include "gpu_raster.hh"
#include "gpudump.hh"
#include "import.hh"
#include "licencesim.hh"
#include "licencetmd.hh"
#include "luacompile.hh"
#include "player.hh"
#include "splashpack.hh"
#include "texture.hh"
#include "unity_import.hh"
#include "webexport.hh"

namespace fs = std::filesystem;

namespace cli {

// import-clips <file> --project <dir> --model <models/x.ext>: the file's
// animations onto the skeleton of that model's imported mesh, with its import
// settings, into clips/<file>/ beside that mesh, as the editor's Add clips from
// model does. The model's own clips' names are taken.
int cmdImportClips(int argc, char** argv) {
    Parser p("import-clips",
             "Writes the file's animations for the skeleton of an imported model, by joint name and with the "
             "model's import settings, into clips/<file>/ beside its meshes, as the editor's Add clips does.");
    args::Positional<std::string> sourceArg(p.args, "file", "the model file holding the animations");
    args::ValueFlag<std::string> projectArg(p.args, "dir", "the project", {"project"});
    args::ValueFlag<std::string> modelArg(p.args, "models/name.ext", "the model whose skeleton takes the clips",
                                          {"model"});
    if (const int rc = p.parse(argc, argv); rc >= 0) return rc;
    if (!sourceArg) return usage();
    try {
        const fs::path source = args::get(sourceArg);
        const fs::path project = args::get(projectArg), model = args::get(modelArg);
        if (project.empty() || model.empty()) return usage();
        const fs::path modelFile = project / model;
        const splash::ImportSettings s = splash::loadImportSettings(project, modelFile);
        splash::ClipTarget t;
        const splash::ImportOutputs outputs = splash::importOutputs(s, modelFile);
        t.outputs = outputs.folder;
        t.folder = splash::clipFolder(source);
        const splash::Mesh mesh = splash::loadMesh(project / outputs.mesh);
        if (!mesh.skin) throw std::runtime_error(outputs.mesh + " has no skeleton");
        for (const splash::Joint& j : mesh.skin->joints) t.joints.push_back(j.name);
        std::error_code ec;
        for (fs::directory_iterator it(project / outputs.folder, ec), end; !ec && it != end; it.increment(ec))
            if (it->path().extension() == ".anim") {
                std::string n = splash::loadAnim(it->path()).name;
                for (char& c : n) c = char(std::tolower(static_cast<unsigned char>(c)));
                t.taken.insert(n);
            }
        splash::ImportedClips c = splash::importClips(source, project, s, t);
        for (size_t i = 0; i < c.clips.size(); i++)
            std::printf("clip %s take %s\n", c.clips[i].c_str(), c.clipTakes[i].c_str());
        std::printf("dropped %d\n", c.droppedJoints);
        for (const std::string& w : c.warnings) std::printf("warning: %s\n", w.c_str());
        return 0;
    } catch (const std::exception& e) {
        std::fprintf(stderr, "error: %s\n", e.what());
        return 1;
    }
}

}  // namespace cli
