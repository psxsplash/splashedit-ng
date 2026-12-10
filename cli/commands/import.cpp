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

int cmdImport(int argc, char** argv) {
    if (argc < 5) return usage();
    try {
        const fs::path model = argv[2];
        splash::ImportSettings s = splash::loadImportSettings(model);
        std::string project;
        for (int i = 3; i < argc; i++) {
            std::string a = argv[i];
            const bool more = i + 1 < argc;
            if (a == "--project" && more) project = argv[++i];
            else if (a == "--scale" && more) s.scale = std::strtof(argv[++i], nullptr);
            else if (a == "--smoothing" && more) s.smoothingAngle = std::strtof(argv[++i], nullptr);
            else if (a == "--merge") s.mergeMeshes = true;
            else if (a == "--bake-lost") s.bakeLost = true;
            else if (a == "--triangles" && more) { const int t = std::atoi(argv[++i]); s.targetTriangles = t > 0 ? t : 0; }
            else if (a == "--up" && more) {
                std::string v = argv[++i];
                if (v == "file") s.up = splash::UpAxis::File;
                else if (v == "y") s.up = splash::UpAxis::YUp;
                else if (v == "z") s.up = splash::UpAxis::ZUp;
                else return usage();
            } else if (a == "--normals" && more) {
                std::string v = argv[++i];
                if (v == "import") s.normals = splash::Normals::Import;
                else if (v == "recompute") s.normals = splash::Normals::Recompute;
                else return usage();
            } else return usage();
        }
        if (project.empty()) return usage();
        static const char* const ups[] = {"file", "y", "z"};
        std::printf("settings scale %g up %s normals %s smoothing %g merge %s triangles %d\n", s.scale, ups[int(s.up)],
                    s.normals == splash::Normals::Recompute ? "recompute" : "import", s.smoothingAngle, s.mergeMeshes ? "yes" : "no",
                    s.targetTriangles);
        splash::ImportedModel m = splash::importModel(model, project, s);
        std::printf("mesh %s (%d triangles)\n", m.mesh.c_str(), m.triangles);
        if (m.sourceTriangles != m.triangles) std::printf("simplified from %d triangles\n", m.sourceTriangles);
        for (size_t i = 0; i < m.materials.size(); i++) {
            const splash::Material& mat = m.materials[i];
            std::printf("material %zu texture %s colour %g %g %g %g\n", i, mat.texture.empty() ? "-" : mat.texture.c_str(),
                        mat.color[0], mat.color[1], mat.color[2], mat.color[3]);
        }
        for (size_t i = 0; i < m.nodes.size(); i++) {
            const splash::ImportedNode& n = m.nodes[i];
            const splash::Transform& t = n.transform;
            std::printf("node %zu parent %d position %.9g %.9g %.9g rotation %.9g %.9g %.9g %.9g scale %.9g %.9g %.9g mesh %s materials %zu name %s\n",
                        i, n.parent, t.position.x, t.position.y, t.position.z, t.rotation.x, t.rotation.y, t.rotation.z,
                        t.rotation.w, t.scale.x, t.scale.y, t.scale.z, n.mesh.empty() ? "-" : n.mesh.c_str(), n.materials.size(),
                        n.name.c_str());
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
