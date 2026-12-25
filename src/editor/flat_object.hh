// The flattened entry (world transform and all) of one object of the scene,
// for the editors that act on an object where it sits in the world.
#pragma once

#include <vector>

#include "scene.hh"

namespace editor {

// `o`'s entry in `flats` (splash::flatten's), or null when it has none.
inline const splash::FlatObject* flatOf(const std::vector<splash::FlatObject>& flats, const splash::Object* o) {
    for (const splash::FlatObject& fo : flats)
        if (fo.object == o) return &fo;
    return nullptr;
}

}  // namespace editor
