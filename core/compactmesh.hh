// A mesh whose triangles share their corners (psxsplash src/mesh/compactmesh.hh,
// splashpack v37): 12 to 20 bytes a triangle in a usual level, against the 52
// of a Tri record.
#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>

namespace splash {

constexpr size_t kTriBytes = 52;
constexpr uint32_t kCompactMeshFlag = 0x100000;  // object flag: meshOffset is a compact mesh
constexpr uint16_t kCompactMeshVersion = 37;
// Up to this many bytes of Tri records a scene keeps them, and exports for the
// engines that do not know compact meshes.
constexpr size_t kCompactAboveBytes = 128 * 1024;

// The compact mesh of `count` Tri records, or nothing when it would not be
// smaller or a triangle has a normal for each corner, which it has no room for. `normals` keeps the normals, which only
// point lights read.
std::vector<uint8_t> compactMesh(const uint8_t* tris, size_t count, bool normals);

// The Tri records of the compact mesh at `mesh`, normals 0 if it has none. Empty when it does
// not fit in `size` bytes or refers to something it does not hold.
std::vector<uint8_t> expandCompactMesh(const uint8_t* mesh, size_t size);

// The Tri records of object `index` of a splashpack, whichever way it holds them.
std::vector<uint8_t> packTriangles(const std::vector<uint8_t>& pack, size_t objectOffset);

}  // namespace splash
