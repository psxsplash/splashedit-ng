#include "editor/tree_filter.hh"

#include <algorithm>
#include <cctype>

namespace editor {

LoadState loadState(const splash::Object& o, bool ancestorOff) {
    if (ancestorOff || !o.active) return LoadState::LeftOut;
    return o.loadsActive() ? LoadState::StartsActive : LoadState::StartsInactive;
}

const std::vector<FilterType>& filterTypes() {
    static const std::vector<FilterType> list = [] {
        std::vector<FilterType> l;
        for (const ComponentInfo& c : components()) {
            if (c.kind == ComponentKind::Light) {
                l.push_back({"Baked light", c.kind});
                l.push_back({"Runtime light", c.kind, true});
            } else {
                l.push_back({c.label, c.kind});
            }
        }
        return l;
    }();
    return list;
}

bool hasType(const splash::Object& o, const FilterType& t) {
    if (!hasComponent(o, t.kind)) return false;
    return t.kind != ComponentKind::Light || o.light->runtime == t.runtime;
}

static bool containsNoCase(const std::string& s, const std::string& part) {
    const auto same = [](unsigned char a, unsigned char b) { return std::tolower(a) == std::tolower(b); };
    return part.empty() || std::search(s.begin(), s.end(), part.begin(), part.end(), same) != s.end();
}

bool TreeFilter::matches(const splash::Object& o, bool ancestorOff) const {
    if (states && !(states & (1u << static_cast<unsigned>(loadState(o, ancestorOff))))) return false;
    if (types) {
        const std::vector<FilterType>& all = filterTypes();
        bool any = false;
        for (size_t i = 0; i < all.size() && !any; ++i) any = (types & (1u << i)) && hasType(o, all[i]);
        if (!any) return false;
    }
    return containsNoCase(o.name, text);
}

bool TreeFilter::matchesTree(const splash::Object& o, bool ancestorOff) const {
    if (matches(o, ancestorOff)) return true;
    return std::any_of(o.children.begin(), o.children.end(),
                       [&](const splash::Object& c) { return matchesTree(c, ancestorOff || !o.active); });
}

static void count(FilterCounts& n, const std::vector<splash::Object>& objects, bool ancestorOff) {
    const std::vector<FilterType>& all = filterTypes();
    for (const splash::Object& o : objects) {
        for (size_t i = 0; i < all.size(); ++i) n.types[i] += hasType(o, all[i]);
        ++n.states[static_cast<int>(loadState(o, ancestorOff))];
        count(n, o.children, ancestorOff || !o.active);
    }
}

FilterCounts filterCounts(const std::vector<splash::Object>& objects) {
    FilterCounts n;
    n.types.resize(filterTypes().size());
    count(n, objects, false);
    return n;
}

}  // namespace editor
