// Levels of detail: the mesh component a farther version of an object is drawn
// with. Shared by the exporter and the Scene view.
#pragma once

#include <array>
#include <functional>
#include <string>

#include "scene.hh"
#include "texture.hh"

namespace splash {

// The average of a texture's opaque texels as an untextured material's colour: the console
// draws a texel twice as bright as a vertex colour of the same numbers.
std::array<float, 3> averageColour(const Image& img);

// `base` drawn with its level `level` (an index into base.lods): that mesh, the
// same materials, no levels of its own and no shadow. `average` gives a texture's
// averageColour; only called for an untextured level. A painted object's colours
// are not in it (see lodPaint).
MeshComponent lodVersion(const MeshComponent& base, size_t level,
                         const std::function<std::array<float, 3>(const std::string& texture)>& average);

// The farthest distance psxsplash can switch at, in metres (0x7fff world units, lodmath.hh).
inline float lodFarthest(float gteScaling) { return 0x7fff * gteScaling / 4096.f; }

// The colours painted on `base` (one per vertex) carried over to `version`: each
// vertex takes that of the nearest one, on the same side of a hard edge.
std::vector<std::array<uint8_t, 3>> lodPaint(const std::vector<std::array<uint8_t, 3>>& paint, const Mesh& base,
                                             const Mesh& version);

}  // namespace splash
