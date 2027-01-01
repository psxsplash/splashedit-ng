#include <algorithm>
#include <cmath>
#include <exception>
#include <functional>
#include <optional>
#include <system_error>
#include <unordered_set>

#include "audio.hh"
#include "editor/catalog.hh"
#include "editor/document.hh"
#include "editor/document/internal.hh"
#include "terrain.hh"
#include "texture.hh"

namespace fs = std::filesystem;

namespace editor {

using namespace document_detail;

namespace {

// "Crate (3)" -> base "Crate" and 3; a name without a number gives 0.
int splitNumbered(const std::string& name, std::string* base) {
    size_t open = name.rfind(" (");
    if (open != std::string::npos && name.size() > open + 3 && name.back() == ')') {
        std::string num = name.substr(open + 2, name.size() - open - 3);
        if (num.find_first_not_of("0123456789") == std::string::npos) {
            *base = name.substr(0, open);
            return std::stoi(num);
        }
    }
    *base = name;
    return 0;
}

// The name Unity gives a copy of `name` among `siblings`: its base with the
// next free number, at least 2.
std::string numberedName(const std::string& name, const std::vector<std::string>& siblings) {
    std::string base;
    splitNumbered(name, &base);
    int next = 1;
    for (const std::string& sib : siblings) {
        std::string b;
        int n = splitNumbered(sib, &b);
        if (b == base) next = std::max(next, n + 1);
    }
    return base + " (" + std::to_string(std::max(next, 2)) + ")";
}

std::vector<std::string> namesOf(const std::vector<splash::Object>& objs) {
    std::vector<std::string> names;
    for (const splash::Object& o : objs) names.push_back(o.name);
    return names;
}

}  // namespace

namespace {
const splash::TerrainComponent* loadedTerrainWithData(const std::vector<splash::Object>& objs,
                                                      const std::string& data) {
    for (const splash::Object& o : objs) {
        if (o.terrain && o.terrain->data == data && splash::terrainLoaded(*o.terrain)) return &*o.terrain;
        if (const splash::TerrainComponent* t = loadedTerrainWithData(o.children, data)) return t;
    }
    return nullptr;
}
bool terrainUses(const std::vector<splash::Object>& objs, const std::string& data) {
    for (const splash::Object& o : objs)
        if ((o.terrain && o.terrain->data == data) || terrainUses(o.children, data)) return true;
    return false;
}
}  // namespace

void Document::giveTerrainsOwnFiles(splash::Object& o, std::vector<std::string>& taken) const {
    if (o.terrain) {
        splash::TerrainComponent& t = *o.terrain;
        const bool shared =
            terrainUses(m_scene.objects, t.data) || std::find(taken.begin(), taken.end(), t.data) != taken.end();
        if (!splash::terrainLoaded(t)) {
            if (const splash::TerrainComponent* src = loadedTerrainWithData(m_scene.objects, t.data)) {
                t.resolution = src->resolution;
                t.heights = src->heights;
                t.cellLayers = src->cellLayers;
            } else if (!t.data.empty() && !m_project.empty()) {
                try {
                    splash::loadTerrainData(t, m_project / t.data);
                } catch (const std::exception&) {
                }
            }
        }
        if (shared) {
            const std::string want = t.data.empty() ? defaultTerrainData(o.name) : t.data;
            t.data = splash::uniqueTerrainData(m_scene, m_project, want, taken);
            if (!m_project.empty() && splash::terrainLoaded(t)) {
                try {
                    splash::saveTerrainData(t, m_project / t.data);
                } catch (const std::exception&) {
                }
            }
        }
        taken.push_back(t.data);
    }
    if (!o.prefab.empty()) return;
    for (splash::Object& c : o.children) giveTerrainsOwnFiles(c, taken);
}

std::optional<ObjectPath> Document::duplicateObject(const ObjectPath& path) {
    const splash::Object* o = object(path);
    if (!o || inInstance(path) || prefabRootLevel(ObjectPath(path.begin(), path.end() - 1))) return std::nullopt;
    const ObjectPath parentPath(path.begin(), path.end() - 1);
    splash::Object copy = *o;
    copy.name = numberedName(o->name, namesOf(parentPath.empty() ? m_scene.objects : object(parentPath)->children));
    std::vector<std::string> taken;
    giveTerrainsOwnFiles(copy, taken);
    ObjectPath at = path;
    ++at.back();
    insertObject(at, std::move(copy));
    return at;
}

std::string Document::copyObject(const ObjectPath& path) const {
    const splash::Object* o = object(path);
    if (!o) return {};
    return splash::writeObjectsText({*o});
}

std::string Document::cutObject(const ObjectPath& path) {
    if (inInstance(path) || prefabRootLevel(ObjectPath(path.begin(), path.end() - 1))) return {};
    std::string text = copyObject(path);
    if (!text.empty()) removeObject(path);
    return text;
}

void Document::batchRestoreSelection() { execute(std::make_unique<SelectionCommand>(m_selection, m_more, true)); }

void Document::batchSetSelection(std::optional<ObjectPath> primary, std::vector<ObjectPath> more) {
    execute(std::make_unique<SelectionCommand>(std::move(primary), std::move(more), false));
}

std::vector<ObjectPath> Document::topLevel(const std::vector<ObjectPath>& paths) const {
    std::vector<ObjectPath> out;
    for (const ObjectPath& p : paths) {
        if (!object(p) || std::find(out.begin(), out.end(), p) != out.end()) continue;
        bool inside = false;
        for (const ObjectPath& q : paths)
            if (q.size() < p.size() && std::equal(q.begin(), q.end(), p.begin()) && object(q)) inside = true;
        if (!inside) out.push_back(p);
    }
    std::sort(out.begin(), out.end());  // lexicographic = depth-first tree order
    return out;
}

int Document::removeObjects(const std::vector<ObjectPath>& paths) {
    std::vector<ObjectPath> go;
    for (const ObjectPath& p : topLevel(paths))
        if (!inInstance(p) && !prefabRootLevel(ObjectPath(p.begin(), p.end() - 1))) go.push_back(p);
    if (go.empty()) return 0;
    beginBatch();
    batchRestoreSelection();
    // Last first: removing one never moves another still to go.
    for (auto it = go.rbegin(); it != go.rend(); ++it) removeObject(*it);
    batchSetSelection(std::nullopt, {});
    endBatch();
    return static_cast<int>(go.size());
}

std::vector<ObjectPath> Document::duplicateObjects(const std::vector<ObjectPath>& paths) {
    std::vector<ObjectPath> src;
    for (const ObjectPath& p : topLevel(paths))
        if (!inInstance(p) && !prefabRootLevel(ObjectPath(p.begin(), p.end() - 1))) src.push_back(p);
    std::vector<ObjectPath> copies;
    if (src.empty()) return copies;
    const std::optional<ObjectPath> primary = m_selection;
    std::optional<size_t> primaryCopy;
    beginBatch();
    batchRestoreSelection();
    // Last first, so each original is still where it was; every copy made
    // before moves with the inserts after it.
    for (auto it = src.rbegin(); it != src.rend(); ++it) {
        std::optional<ObjectPath> at = duplicateObject(*it);
        if (!at) continue;
        for (ObjectPath& c : copies) c = *shifted(c, *at, +1);
        if (primary && *primary == *it) primaryCopy = copies.size();
        copies.push_back(*at);
    }
    if (!copies.empty()) {
        const size_t pi = primaryCopy ? *primaryCopy : 0;
        std::vector<ObjectPath> more;
        for (size_t i = copies.size(); i-- > 0;)  // tree order
            if (i != pi) more.push_back(copies[i]);
        batchSetSelection(copies[pi], more);
    }
    endBatch();
    std::reverse(copies.begin(), copies.end());
    return copies;
}

std::string Document::copyObjects(const std::vector<ObjectPath>& paths) const {
    std::vector<splash::Object> objs;
    for (const ObjectPath& p : topLevel(paths)) objs.push_back(*object(p));
    if (objs.empty()) return {};
    return splash::writeObjectsText(objs);
}

std::string Document::cutObjects(const std::vector<ObjectPath>& paths) {
    std::vector<ObjectPath> go;
    for (const ObjectPath& p : topLevel(paths))
        if (!inInstance(p) && !prefabRootLevel(ObjectPath(p.begin(), p.end() - 1))) go.push_back(p);
    std::string text = copyObjects(go);
    if (!text.empty()) removeObjects(go);
    return text;
}

std::optional<ObjectPath> Document::pasteObjects(const std::string& text, const std::optional<ObjectPath>& after,
                                                 float step) {
    std::optional<std::vector<splash::Object>> objs = splash::readObjectsText(text);
    if (!objs) return std::nullopt;
    ObjectPath parentPath;
    size_t index = m_scene.objects.size();
    // Pasted onto an instance's content: after the instance instead.
    std::optional<ObjectPath> anchor = after;
    if (anchor && !anchor->empty() && object(*anchor) && inInstance(*anchor)) anchor = instanceRoot(*anchor);
    if (anchor && !anchor->empty() && object(*anchor)) {
        parentPath.assign(anchor->begin(), anchor->end() - 1);
        index = static_cast<size_t>(anchor->back()) + 1;
    }
    // Prefab mode: into the root, last.
    if (prefabRootLevel(parentPath) && !m_scene.objects.empty()) {
        parentPath = {0};
        index = m_scene.objects[0].children.size();
    }
    const std::vector<splash::Object>& siblings = *childrenMut(parentPath);
    // Moved off what it would cover: k steps along X, the least k at which no
    // pasted object sits on a sibling copied from the same object: the same
    // name but for its number, and the same in all but name and position.
    auto kind = [](const splash::Object& o) {
        splash::Object k = o;
        splitNumbered(o.name, &k.name);
        const std::string base = k.name;
        k.name.clear();
        k.transform.position = {};
        return base + '\n' + splash::writeObjectsText({k});
    };
    std::vector<std::string> sibKinds;
    for (const splash::Object& sib : siblings) sibKinds.push_back(kind(sib));
    auto covers = [&](const splash::Object& o, const std::string& k, float dx) {
        const splash::Vec3 p{o.transform.position.x + dx, o.transform.position.y, o.transform.position.z};
        auto near = [](float a, float b) { return std::fabs(a - b) <= 1e-4f; };
        for (size_t i = 0; i < siblings.size(); ++i) {
            const splash::Vec3& q = siblings[i].transform.position;
            if (near(q.x, p.x) && near(q.y, p.y) && near(q.z, p.z) && sibKinds[i] == k) return true;
        }
        return false;
    };
    if (step > 0) {
        std::vector<std::string> kinds;
        for (const splash::Object& o : *objs) kinds.push_back(kind(o));
        float dx = 0;
        for (int k = 0; k <= static_cast<int>(siblings.size()); ++k, dx = step * static_cast<float>(k)) {
            bool hit = false;
            for (size_t i = 0; i < objs->size() && !hit; ++i) hit = covers((*objs)[i], kinds[i], dx);
            if (!hit) break;
        }
        for (splash::Object& o : *objs) o.transform.position.x += dx;
    }
    std::vector<std::string> names = namesOf(siblings);
    std::vector<std::string> taken;
    for (splash::Object& o : *objs) giveTerrainsOwnFiles(o, taken);
    std::vector<std::unique_ptr<Command>> parts;
    const size_t count = objs->size();
    // Several pasted: they become the selection, and undo restores the one before.
    if (count > 1) parts.push_back(std::make_unique<SelectionCommand>(m_selection, m_more, true));
    ObjectPath at = parentPath;
    at.push_back(0);
    std::vector<ObjectPath> pasted;
    for (splash::Object& o : *objs) {
        if (std::find(names.begin(), names.end(), o.name) != names.end()) o.name = numberedName(o.name, names);
        names.push_back(o.name);
        at.back() = static_cast<int>(index++);
        pasted.push_back(at);
        parts.push_back(std::make_unique<StructureCommand>(at, std::move(o), true));
    }
    if (count > 1) {
        pasted.pop_back();
        parts.push_back(std::make_unique<SelectionCommand>(at, pasted, false));
    }
    execute(std::make_unique<GroupCommand>(std::move(parts)));
    // Pasted instances are links: fill them in.
    if (text.find("\"prefab\"") != std::string::npos) resolvePrefabs();
    return at;
}

Document::ComponentPaste Document::componentPaste(const std::vector<ObjectPath>& paths,
                                                  const ComponentClip& clip) const {
    ComponentPaste r;
    for (const ObjectPath& p : paths) {
        const splash::Object* o = object(p);
        if (!o) continue;
        const std::string why = inInstance(p) ? "Part of a prefab" : cannotPaste(*o, clip);
        if (why.empty()) {
            r.takes.push_back(p);
            r.replaces += hasComponent(*o, clip.kind);
        } else if (!r.leftOut++) {
            r.why = why;
        }
    }
    return r;
}

int Document::pasteComponent(const std::vector<ObjectPath>& paths, const ComponentClip& clip) {
    std::vector<std::string> taken;
    return editMany(componentPaste(paths, clip).takes, [&](splash::Object& o) {
        editor::pasteComponent(o, clip);
        if (clip.kind == ComponentKind::Terrain) giveTerrainsOwnFiles(o, taken);
    });
}

std::optional<ObjectPath> Document::moveObject(const ObjectPath& from, const ObjectPath& toParent, int index) {
    const splash::Object* o = object(from);
    if (!o || index < 0) return std::nullopt;
    if (!toParent.empty() && !object(toParent)) return std::nullopt;
    // An instance's content stays where its prefab has it, and nothing goes in.
    if (inInstance(from) || prefabRootLevel(ObjectPath(from.begin(), from.end() - 1)) || prefabRootLevel(toParent))
        return std::nullopt;
    if (!toParent.empty() && (inInstance(toParent) || !object(toParent)->prefab.empty())) return std::nullopt;
    // Into itself or its own subtree.
    if (toParent.size() >= from.size() && std::equal(from.begin(), from.end(), toParent.begin())) return std::nullopt;
    const std::vector<splash::Object>& kids = toParent.empty() ? m_scene.objects : object(toParent)->children;
    index = std::min(index, static_cast<int>(kids.size()));
    const ObjectPath fromParent(from.begin(), from.end() - 1);
    // Where the object lands once it has been taken out.
    ObjectPath to = *shifted(toParent, from, -1);
    if (fromParent == toParent && from.back() < index) --index;
    to.push_back(index);
    if (to == from) return std::nullopt;
    const splash::Transform before = o->transform;
    splash::Transform after;
    const World w = worldOf(*this, from);
    if (toParent.empty()) {
        after.position = w.pos;
        after.rotation = w.rot;
        after.scale = w.scale;
    } else {
        after = localUnder(worldOf(*this, toParent), w);
    }
    execute(std::make_unique<MoveCommand>(from, to, before, after));
    return to;
}

namespace {

// Where the object at `p` is after the object at `from` moved to `to`
// (MoveCommand): it went along when it is that object or inside it.
ObjectPath movedPath(const ObjectPath& p, const ObjectPath& from, const ObjectPath& to) {
    if (p.size() >= from.size() && std::equal(from.begin(), from.end(), p.begin())) {
        ObjectPath q = to;
        q.insert(q.end(), p.begin() + static_cast<std::ptrdiff_t>(from.size()), p.end());
        return q;
    }
    return *shifted(*shifted(p, from, -1), to, +1);
}

}  // namespace

std::optional<std::vector<ObjectPath>> Document::moveObjects(const std::vector<ObjectPath>& from,
                                                             const ObjectPath& toParent, int index) {
    std::vector<ObjectPath> go = topLevel(from);
    if (go.empty() || index < 0) return std::nullopt;
    if (!toParent.empty() && !object(toParent)) return std::nullopt;
    // What moveObject refuses, checked for all of them first: none move if one cannot.
    if (prefabRootLevel(toParent)) return std::nullopt;
    if (!toParent.empty() && (inInstance(toParent) || !object(toParent)->prefab.empty())) return std::nullopt;
    for (const ObjectPath& p : go) {
        if (inInstance(p) || prefabRootLevel(ObjectPath(p.begin(), p.end() - 1))) return std::nullopt;
        if (toParent.size() >= p.size() && std::equal(p.begin(), p.end(), toParent.begin())) return std::nullopt;
    }
    const std::vector<splash::Object>& kids = toParent.empty() ? m_scene.objects : object(toParent)->children;
    index = std::min(index, static_cast<int>(kids.size()));
    // Already side by side under `toParent` where they would land: no change.
    {
        bool inPlace = true;
        int before = 0;  // how many of them sit before `index`
        for (size_t i = 0; i < go.size() && inPlace; ++i) {
            const ObjectPath& p = go[i];
            inPlace = ObjectPath(p.begin(), p.end() - 1) == toParent && p.back() == go[0].back() + static_cast<int>(i);
            if (p.back() < index) ++before;
        }
        if (inPlace && go[0].back() == index - before) return go;
    }
    // They go in front of the first sibling at `index` that is not one of
    // them (the anchor), or last when there is none. Every path in play is
    // carried along as each one moves.
    std::optional<ObjectPath> anchor;
    for (int i = index; i < static_cast<int>(kids.size()); ++i) {
        ObjectPath a = toParent;
        a.push_back(i);
        if (std::find(go.begin(), go.end(), a) == go.end()) {
            anchor = a;
            break;
        }
    }
    ObjectPath parent = toParent;
    std::optional<ObjectPath> primary = m_selection;
    std::vector<ObjectPath> more = m_more;
    beginBatch();
    batchRestoreSelection();
    for (size_t i = 0; i < go.size(); ++i) {
        const ObjectPath at = go[i];
        const int to = anchor ? anchor->back() : static_cast<int>(childrenMut(parent)->size());
        const std::optional<ObjectPath> landed = moveObject(at, parent, to);
        if (!landed) continue;  // already right there
        for (ObjectPath& p : go) p = movedPath(p, at, *landed);
        if (anchor) anchor = movedPath(*anchor, at, *landed);
        parent = movedPath(parent, at, *landed);
        if (primary) primary = movedPath(*primary, at, *landed);
        for (ObjectPath& p : more) p = movedPath(p, at, *landed);
    }
    batchSetSelection(primary, more);
    endBatch();
    return go;
}

}  // namespace editor
