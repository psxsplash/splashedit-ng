#pragma once
// The Scene panel's filter: text in the name, component types and the state
// the scene loads an object in.

#include <cstdint>
#include <string>
#include <vector>

#include "editor/catalog.hh"
#include "scene.hh"

namespace editor {

// How an object is when the scene loads. An object under a switched-off one is
// left out with it.
enum class LoadState { StartsActive, StartsInactive, LeftOut };
LoadState loadState(const splash::Object& o, bool ancestorOff);

// A type the filter lists: a component, with a light baked into the vertex
// colours apart from one the console computes.
struct FilterType {
    const char* label;  // "Runtime light"
    ComponentKind kind;
    bool runtime = false;  // Light only: the runtime ones
};
// In the pickers' order. At most 32: TreeFilter has a bit for each.
const std::vector<FilterType>& filterTypes();
bool hasType(const splash::Object& o, const FilterType& t);

struct TreeFilter {
    std::string text;     // in the object's name, any case
    uint32_t types = 0;   // bit i = filterTypes()[i]; an object with any of them passes. 0 = every type
    uint32_t states = 0;  // bit i = LoadState i, the same way

    bool narrowed() const { return types || states; }  // by more than text
    bool empty() const { return text.empty() && !narrowed(); }
    void clear() { *this = {}; }
    bool operator==(const TreeFilter&) const = default;

    bool matches(const splash::Object& o, bool ancestorOff) const;
    // `o` or an object under it does.
    bool matchesTree(const splash::Object& o, bool ancestorOff) const;
};

// How many objects have each type and state.
struct FilterCounts {
    std::vector<int> types;
    int states[3] = {};
};
FilterCounts filterCounts(const std::vector<splash::Object>& objects);

}  // namespace editor
