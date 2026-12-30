// Making an object's levels of detail (splash::LodLevel). No UI.
#pragma once

#include <filesystem>
#include <string>

#include "editor/document.hh"

namespace editor {

struct SimplerMesh {
    std::string mesh;           // project-relative; empty when `error` says why not
    int before = 0, after = 0;  // triangles
    std::string error;
};

// `mesh` brought down to about `target` triangles (core/simplify.hh, normals
// recomputed at 60 degrees as an import's), written as lods/<name>_<triangles>.mesh,
// with a number after it when another mesh has that name. Outside models/, so that
// importing the model again leaves it there. Not written, with an error, when
// simplifying keeps more than nine tenths of it.
SimplerMesh makeSimplerMesh(const std::filesystem::path& project, const std::string& mesh, int target);

// Why the object at `path` can have no (more) levels of detail; empty when it can.
std::string lodBlocker(const Document& doc, const ObjectPath& path);

// Adds a level to the object at `path` as one undo step: half the triangles of
// its last one, from where lodDistance says. The error, or empty.
std::string addSimplerLevel(Document& doc, const ObjectPath& path);

// Where the next level of the object at `path` starts, in metres: four times
// its longest side, at least 10, then twice as far as the one before.
float lodDistance(const Document& doc, const ObjectPath& path);

}  // namespace editor
