// Furniture the player can walk into: a static mesh that is open on a side, as a
// bookcase, with something in the opening that has no collider, as its books.
// Nothing keeps the nav bake from making a floor in there.
#pragma once

#include <functional>
#include <vector>

#include "navregion.hh"

namespace splash {

struct WalkIn {
    size_t shell = 0, cover = 0;  // indices into the objects
    Vec3 at;                      // a place inside, on the floor
};
// `cover[i]`: object i is drawn, stands still and has no collider. `reached` is
// asked for only when there is a candidate: a flag per region of `nav`.
// At most one entry per shell.
std::vector<WalkIn> walkInFurniture(const std::vector<NavInputObject>& objects, const std::vector<bool>& cover,
                                    const NavMesh& nav, const std::function<std::vector<bool>()>& reached,
                                    const Mover& by);

}  // namespace splash
