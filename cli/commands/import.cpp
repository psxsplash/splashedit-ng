#include "import.hh"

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

int cmdImport(int argc, char** argv) {
    Parser p("import",
             "Writes the model's .mesh files to meshes/ and its textures to textures/ in the project, under the "
             "model's path in models/, as the editor does. The settings "
             "start from <model>.import.json beside the model when there is one.");
    args::Positional<std::string> modelArg(p.args, "model", "the model (glTF, FBX, OBJ or .blend)");
    args::ValueFlag<std::string> projectArg(p.args, "dir", "the project", {"project"});
    args::ValueFlag<std::string> scaleArg(p.args, "f", "the import scale", {"scale"});
    args::ValueFlag<std::string> upArg(p.args, "file|y|z", "the up axis", {"up"});
    args::ValueFlag<std::string> normalsArg(p.args, "import|recompute", "the normals", {"normals"});
    args::ValueFlag<std::string> smoothingArg(p.args, "deg", "the smoothing angle", {"smoothing"});
    args::Flag mergeArg(p.args, "merge", "merges the meshes into one", {"merge"});
    args::ValueFlag<std::string> trianglesArg(p.args, "n", "simplifies to this many triangles", {"triangles"});
    args::Flag bakeLostArg(p.args, "bake-lost",
                           "shades the textures with the detail simplifying to --triangles removed", {"bake-lost"});
    if (const int rc = p.parse(argc, argv); rc >= 0) return rc;
    if (!modelArg) return usage();
    try {
        const fs::path model = args::get(modelArg);
        const std::string project = args::get(projectArg);
        splash::ImportSettings s = splash::loadImportSettings(project, model);
        if (scaleArg) s.scale = std::strtof(args::get(scaleArg).c_str(), nullptr);
        if (smoothingArg) s.smoothingAngle = std::strtof(args::get(smoothingArg).c_str(), nullptr);
        if (mergeArg) s.mergeMeshes = true;
        if (bakeLostArg) s.bakeLost = true;
        if (trianglesArg) {
            const int t = std::atoi(args::get(trianglesArg).c_str());
            s.targetTriangles = t > 0 ? t : 0;
        }
        if (upArg) {
            std::string v = args::get(upArg);
            if (v == "file")
                s.up = splash::UpAxis::File;
            else if (v == "y")
                s.up = splash::UpAxis::YUp;
            else if (v == "z")
                s.up = splash::UpAxis::ZUp;
            else
                return usage();
        }
        if (normalsArg) {
            std::string v = args::get(normalsArg);
            if (v == "import")
                s.normals = splash::Normals::Import;
            else if (v == "recompute")
                s.normals = splash::Normals::Recompute;
            else
                return usage();
        }
        if (project.empty()) return usage();
        static const char* const ups[] = {"file", "y", "z"};
        std::printf("settings scale %g up %s normals %s smoothing %g merge %s triangles %d\n", s.scale, ups[int(s.up)],
                    s.normals == splash::Normals::Recompute ? "recompute" : "import", s.smoothingAngle,
                    s.mergeMeshes ? "yes" : "no", s.targetTriangles);
        splash::ImportedModel m = splash::importModel(model, project, s);
        std::printf("mesh %s (%d triangles)\n", m.mesh.c_str(), m.triangles);
        if (m.sourceTriangles != m.triangles) std::printf("simplified from %d triangles\n", m.sourceTriangles);
        for (size_t i = 0; i < m.materials.size(); i++) {
            const splash::Material& mat = m.materials[i];
            std::printf("material %zu texture %s colour %g %g %g %g\n", i,
                        mat.texture.empty() ? "-" : mat.texture.c_str(), mat.color[0], mat.color[1], mat.color[2],
                        mat.color[3]);
        }
        for (size_t i = 0; i < m.nodes.size(); i++) {
            const splash::ImportedNode& n = m.nodes[i];
            const splash::Transform& t = n.transform;
            std::printf(
                "node %zu parent %d position %.9g %.9g %.9g rotation %.9g %.9g %.9g %.9g scale %.9g %.9g %.9g mesh %s "
                "materials %zu name %s\n",
                i, n.parent, t.position.x, t.position.y, t.position.z, t.rotation.x, t.rotation.y, t.rotation.z,
                t.rotation.w, t.scale.x, t.scale.y, t.scale.z, n.mesh.empty() ? "-" : n.mesh.c_str(),
                n.materials.size(), n.name.c_str());
        }
        if (m.skinned) std::printf("skinned %s\n", m.mesh.c_str());
        for (const splash::ImportedNode& n : m.nodes)
            if (n.skinned) std::printf("skinned %s\n", n.mesh.c_str());
        for (const std::string& c : m.clips) std::printf("clip %s\n", c.c_str());
        for (const std::string& w : m.warnings) std::printf("warning: %s\n", w.c_str());
        return 0;
    } catch (const std::exception& e) {
        std::fprintf(stderr, "error: %s\n", e.what());
        return 1;
    }
}

}  // namespace cli
