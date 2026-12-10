#include <bit>
#include <cmath>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <exception>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <random>
#include <stdexcept>
#include <vector>
#include <string>

#include "luacompile.hh"
#include "audio.hh"
#include "blocks.hh"
#include "budget.hh"
#include "disc.hh"
#include "font.hh"
#include "gpu_raster.hh"
#include "gpudump.hh"
#include "import.hh"
#include "licencesim.hh"
#include "licencetmd.hh"
#include "player.hh"
#include "webexport.hh"
#include "splashpack.hh"
#include "texture.hh"
#include "unity_import.hh"

#include "../common.h"
#include "commands.h"

namespace fs = std::filesystem;

namespace cli {

// import-clips <file> --project <dir> --model <models/x.ext>: the file's
// animations onto the skeleton of models/<x>.mesh, with that model's import
// settings, into models/<x>/clips/<file>/, as the editor's Add clips from
// model does. The model's own clips' names are taken.
int cmdImportClips(int argc, char** argv) {
    if (argc < 6) return usage();
    try {
        const fs::path source = argv[2];
        fs::path project, model;
        for (int i = 3; i < argc; i++) {
            std::string a = argv[i];
            if (a == "--project" && i + 1 < argc) project = argv[++i];
            else if (a == "--model" && i + 1 < argc) model = argv[++i];
            else return usage();
        }
        if (project.empty() || model.empty()) return usage();
        const fs::path modelFile = project / model;
        const splash::ImportSettings s = splash::loadImportSettings(modelFile);
        splash::ClipTarget t;
        t.model = splash::importName(modelFile);
        t.folder = splash::clipFolder(source);
        const splash::Mesh mesh = splash::loadMesh(project / "models" / (t.model + ".mesh"));
        if (!mesh.skin) throw std::runtime_error("models/" + t.model + ".mesh has no skeleton");
        for (const splash::Joint& j : mesh.skin->joints) t.joints.push_back(j.name);
        std::error_code ec;
        for (fs::directory_iterator it(project / "models" / t.model, ec), end; !ec && it != end; it.increment(ec))
            if (it->path().extension() == ".anim") {
                std::string n = splash::loadAnim(it->path()).name;
                for (char& c : n) c = char(std::tolower(static_cast<unsigned char>(c)));
                t.taken.insert(n);
            }
        splash::ImportedClips c = splash::importClips(source, project, s, t);
        for (size_t i = 0; i < c.clips.size(); i++) std::printf("clip %s take %s\n", c.clips[i].c_str(), c.clipTakes[i].c_str());
        std::printf("dropped %d\n", c.droppedJoints);
        for (const std::string& w : c.warnings) std::printf("warning: %s\n", w.c_str());
        return 0;
    } catch (const std::exception& e) {
        std::fprintf(stderr, "error: %s\n", e.what());
        return 1;
    }
}

}  // namespace cli
