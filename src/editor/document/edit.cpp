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

namespace document_detail {

// The object at `p` after a sibling was inserted at (delta +1) or removed
// from (delta -1) `at`; nullopt if `p` was the removed object or inside it.
std::optional<ObjectPath> shifted(ObjectPath p, const ObjectPath& at, int delta) {
    const size_t d = at.size() - 1;
    if (p.size() < at.size() || !std::equal(at.begin(), at.end() - 1, p.begin())) return p;
    if (delta < 0 && p[d] == at[d]) return std::nullopt;
    if (p[d] >= at[d]) p[d] += delta;
    return p;
}

// Copies an object without its children, which can be large and which an
// edit of the object itself never touches.
splash::Object shallowCopy(splash::Object& o) {
    std::vector<splash::Object> kids = std::move(o.children);
    o.children.clear();
    splash::Object copy = o;
    o.children = std::move(kids);
    return copy;
}

// Replaces everything but the children.
void assignShallow(splash::Object& dst, const splash::Object& src) {
    std::vector<splash::Object> kids = std::move(dst.children);
    dst = src;
    dst.children = std::move(kids);
}

splash::Quat mulQ(splash::Quat a, splash::Quat b) {
    return {a.w * b.x + a.x * b.w + a.y * b.z - a.z * b.y, a.w * b.y + a.y * b.w + a.z * b.x - a.x * b.z,
            a.w * b.z + a.z * b.w + a.x * b.y - a.y * b.x, a.w * b.w - a.x * b.x - a.y * b.y - a.z * b.z};
}

World worldOf(const Document& doc, const ObjectPath& path) {
    World w;
    for (size_t n = 1; n <= path.size(); ++n) {
        const splash::Transform& t = doc.object(ObjectPath(path.begin(), path.begin() + n))->transform;
        if (n == 1) {
            w.pos = t.position;
            w.rot = t.rotation;
            w.scale = t.scale;
        } else {
            w.pos = w.m.point(t.position);
            w.rot = mulQ(w.rot, t.rotation);
            w.scale = splash::scale(w.scale, t.scale);
        }
        w.m = splash::Mat34::trs(w.pos, w.rot, w.scale);
    }
    return w;
}

// The local transform that puts an object at `w` under a parent at `p`.
splash::Transform localUnder(const World& p, const World& w) {
    splash::Transform t;
    const float(*m)[4] = p.m.m;
    splash::Vec3 d = w.pos - p.m.position();
    float a = m[0][0], b = m[0][1], c = m[0][2], e = m[1][0], f = m[1][1], g = m[1][2], h = m[2][0], i = m[2][1],
          k = m[2][2];
    float det = a * (f * k - g * i) - b * (e * k - g * h) + c * (e * i - f * h);
    if (std::fabs(det) < 1e-12f) {
        t.position = d;
    } else {
        float inv = 1.0f / det;
        t.position = {((f * k - g * i) * d.x + (c * i - b * k) * d.y + (b * g - c * f) * d.z) * inv,
                      ((g * h - e * k) * d.x + (a * k - c * h) * d.y + (c * e - a * g) * d.z) * inv,
                      ((e * i - f * h) * d.x + (b * h - a * i) * d.y + (a * f - b * e) * d.z) * inv};
    }
    t.rotation = mulQ({-p.rot.x, -p.rot.y, -p.rot.z, p.rot.w}, w.rot);
    auto div = [](float x, float y) { return y != 0 ? x / y : x; };
    t.scale = {div(w.scale.x, p.scale.x), div(w.scale.y, p.scale.y), div(w.scale.z, p.scale.z)};
    return t;
}

}  // namespace document_detail

void Document::shiftPaths(const ObjectPath& at, int delta) {
    if (at.empty()) return;
    if (m_selection) m_selection = shifted(*m_selection, at, delta);
    if (m_pinned) m_pinned = shifted(*m_pinned, at, delta);
    std::vector<ObjectPath> more;
    for (const ObjectPath& p : m_more)
        if (auto q = shifted(p, at, delta)) more.push_back(*q);
    m_more = std::move(more);
    // The primary went: the one selected before it takes over.
    if (!m_selection && !m_more.empty()) {
        m_selection = m_more.back();
        m_more.pop_back();
    }
    std::set<ObjectPath> collapsed;
    for (const ObjectPath& p : m_collapsed)
        if (p.empty())
            collapsed.insert(p);
        else if (auto q = shifted(p, at, delta))
            collapsed.insert(*q);
    m_collapsed = std::move(collapsed);
}

void Document::clearHistory() {
    m_history.clear();
    m_cursor = 0;
    m_savedCursor = 0;
    m_mergeOpen = false;
}

void Document::execute(std::unique_ptr<Command> cmd, bool mergeable) {
    cmd->apply(*this);
    ++m_revision;
    if (m_batch) {
        m_batch->push_back(std::move(cmd));
        return;
    }
    record(std::move(cmd), mergeable);
}

void Document::beginBatch() { m_batch.emplace(); }

void Document::endBatch() {
    if (!m_batch) return;
    std::vector<std::unique_ptr<Command>> parts = std::move(*m_batch);
    m_batch.reset();
    if (!parts.empty()) record(std::make_unique<GroupCommand>(std::move(parts)), false);
}

void Document::cancelBatch() {
    if (!m_batch) return;
    std::vector<std::unique_ptr<Command>> parts = std::move(*m_batch);
    m_batch.reset();
    if (parts.empty()) return;
    for (auto it = parts.rbegin(); it != parts.rend(); ++it) (*it)->revert(*this);
    refill();
    ++m_revision;
}

void Document::record(std::unique_ptr<Command> cmd, bool mergeable) {
    if (mergeable && m_mergeOpen && m_cursor > 0 && m_cursor == m_history.size() &&
        m_history[m_cursor - 1]->merge(*cmd)) {
        // The merged step no longer matches what was saved, if it was the saved one.
        if (m_savedCursor == m_cursor) m_savedCursor = kNever;
        return;
    }
    if (m_savedCursor != kNever && m_savedCursor > m_cursor)
        m_savedCursor = kNever;  // the saved state is being dropped
    m_history.resize(m_cursor);
    m_history.push_back(std::move(cmd));
    m_cursor = m_history.size();
    m_mergeOpen = mergeable;
}

namespace {

// `after` differs from `before` (an instance, children left out) in more
// than what an instance overrides: its name, active flags, spawn pool and
// transform.
bool touchesContent(splash::Object before, splash::Object after) {
    if (before.prefab != after.prefab) return true;
    after.name = before.name;
    after.active = before.active;
    after.startActive = before.startActive;
    after.spawnPool = before.spawnPool;
    after.spawnPoolName = before.spawnPoolName;
    after.transform = before.transform;
    after.extra = before.extra;
    before.prefab.clear();
    after.prefab.clear();
    return splash::writeObjectsText({before}) != splash::writeObjectsText({after});
}

}  // namespace

bool Document::edit(const ObjectPath& path, const std::function<void(splash::Object&)>& fn,
                    const std::string& mergeKey) {
    splash::Object* o = objectMut(path);
    if (!o || inInstance(path)) return false;
    splash::Object before = shallowCopy(*o);
    splash::Object after = before;
    fn(after);
    after.children.clear();
    if (!before.prefab.empty() && touchesContent(before, after)) return false;
    execute(std::make_unique<EditCommand>(path, std::move(before), std::move(after), mergeKey), !mergeKey.empty());
    return true;
}

int Document::editMany(const std::vector<ObjectPath>& paths, const std::function<void(splash::Object&)>& fn,
                       const std::string& mergeKey) {
    return editEach(paths, [&](const ObjectPath&, splash::Object& o) { fn(o); }, mergeKey);
}

int Document::editEach(const std::vector<ObjectPath>& paths,
                       const std::function<void(const ObjectPath&, splash::Object&)>& fn, const std::string& mergeKey) {
    std::vector<std::unique_ptr<Command>> parts;
    std::vector<ObjectPath> edited;
    for (const ObjectPath& path : paths) {
        splash::Object* o = objectMut(path);
        if (!o || inInstance(path)) continue;
        splash::Object before = shallowCopy(*o);
        splash::Object after = before;
        fn(path, after);
        after.children.clear();
        if (!before.prefab.empty() && touchesContent(before, after)) continue;
        parts.push_back(std::make_unique<EditCommand>(path, std::move(before), std::move(after), mergeKey));
        edited.push_back(path);
    }
    if (parts.empty()) return 0;
    const int n = int(parts.size());
    if (mergeKey.empty())
        execute(std::make_unique<GroupCommand>(std::move(parts)));
    else
        execute(std::make_unique<GroupCommand>(std::move(parts), mergeKey, std::move(edited)), true);
    return n;
}

int Document::renameObject(const ObjectPath& path, const std::string& name) {
    const splash::Object* target = object(path);
    if (!target || name.empty() || target->name == name || inInstance(path)) return -1;
    const std::string oldName = target->name;
    bool retarget = target->room.has_value();
    std::vector<ObjectPath> portals;
    for (const ObjectPath& p : flatPaths()) {
        const splash::Object* o = object(p);
        if (p != path && o->room && o->name == oldName) retarget = false;
        if (o->portal && (o->portal->roomA == oldName || o->portal->roomB == oldName)) portals.push_back(p);
    }
    if (!retarget) portals.clear();
    auto follow = [&](splash::Object& ob) {
        if (ob.portal && ob.portal->roomA == oldName) ob.portal->roomA = name;
        if (ob.portal && ob.portal->roomB == oldName) ob.portal->roomB = name;
    };
    // One command per path: the renamed object retargets its own portal (if
    // it has one) in its rename edit.
    const bool selfPortal = std::find(portals.begin(), portals.end(), path) != portals.end();

    std::vector<std::unique_ptr<Command>> parts;
    auto add = [&](const ObjectPath& p, const std::function<void(splash::Object&)>& fn) {
        splash::Object before = shallowCopy(*objectMut(p));
        splash::Object after = before;
        fn(after);
        after.children.clear();
        parts.push_back(std::make_unique<EditCommand>(p, std::move(before), std::move(after), std::string()));
    };
    add(path, [&](splash::Object& ob) {
        ob.name = name;
        if (selfPortal) follow(ob);
    });
    for (const ObjectPath& p : portals)
        if (p != path) add(p, follow);
    const int n = int(portals.size());
    execute(std::make_unique<GroupCommand>(std::move(parts)));
    return n;
}

int Document::replaceTrees(std::vector<std::pair<ObjectPath, splash::Object>> trees) {
    std::vector<std::unique_ptr<Command>> parts;
    for (auto& [path, obj] : trees) {
        const splash::Object* o = object(path);
        if (!o || inInstance(path)) continue;
        parts.push_back(std::make_unique<TreeCommand>(path, *o, std::move(obj)));
    }
    if (parts.empty()) return 0;
    const int n = int(parts.size());
    execute(std::make_unique<GroupCommand>(std::move(parts)));
    return n;
}

void Document::editSettings(const std::function<void(splash::SceneSettings&)>& fn, const std::string& mergeKey) {
    splash::SceneSettings after = m_scene.settings;
    fn(after);
    execute(std::make_unique<SettingsCommand>(m_scene.settings, std::move(after), mergeKey), !mergeKey.empty());
}

bool Document::editSpriteSheets(const std::function<void(std::vector<splash::SpriteSheet>&)>& fn,
                                const std::string& mergeKey) {
    std::vector<splash::SpriteSheet> after = m_scene.spriteSheets;
    fn(after);
    if (after == m_scene.spriteSheets) return false;
    // A rename (same sheets, one's name changed) carries the UI images that
    // show a cell of it, in every canvas, in the same undo step. Deleting a
    // sheet leaves them naming it: the element's problem marker shows that.
    std::optional<std::pair<std::vector<splash::UICanvas>, std::vector<splash::UICanvas>>> canvases;
    std::optional<std::pair<std::string, std::string>> tileset;
    if (after.size() == m_scene.spriteSheets.size()) {
        std::vector<splash::UICanvas> cv = m_scene.canvases;
        bool changed = false;
        for (size_t i = 0; i < after.size(); i++) {
            // An animation's rename, the same way.
            const auto &was = m_scene.spriteSheets[i].anims, &is = after[i].anims;
            for (size_t a = 0; was.size() == is.size() && a < is.size(); a++) {
                if (was[a].name == is[a].name || was[a].name.empty() ||
                    std::any_of(is.begin(), is.end(),
                                [&](const splash::SpriteAnim& x) { return x.name == was[a].name; }))
                    continue;
                for (splash::UICanvas& c : cv)
                    for (splash::UIElement& e : c.elements)
                        if (e.type == splash::UIElementType::Image && e.sheet == m_scene.spriteSheets[i].name &&
                            e.anim == was[a].name)
                            e.anim = is[a].name, changed = true;
            }
            const std::string& from = m_scene.spriteSheets[i].name;
            const std::string& to = after[i].name;
            if (from == to || from.empty()) continue;
            // Another sheet still has the old name: the images keep pointing at it.
            if (std::any_of(after.begin(), after.end(), [&](const splash::SpriteSheet& s) { return s.name == from; }))
                continue;
            for (splash::UICanvas& c : cv)
                for (splash::UIElement& e : c.elements)
                    if (splash::takesTexture(e) && e.sheet == from) e.sheet = to, changed = true;
            if (m_scene.tilemap && m_scene.tilemap->tileset == from) tileset.emplace(from, to);
        }
        if (changed) canvases.emplace(m_scene.canvases, std::move(cv));
    }
    execute(std::make_unique<SpriteSheetsCommand>(m_scene.spriteSheets, std::move(after), mergeKey, std::move(canvases),
                                                  std::move(tileset)),
            !mergeKey.empty());
    return true;
}

bool Document::editTilemap(const std::function<void(std::optional<splash::Tilemap>&)>& fn,
                           const std::string& mergeKey) {
    std::optional<splash::Tilemap> after = m_scene.tilemap;
    fn(after);
    if (after == m_scene.tilemap) return false;
    execute(std::make_unique<TilemapCommand>(m_scene.tilemap, std::move(after), mergeKey), !mergeKey.empty());
    return true;
}

bool Document::insertObject(const ObjectPath& path, splash::Object obj) {
    if (path.empty()) return false;
    ObjectPath at = path;
    // Prefab mode: the root is the prefab's only top-level object, so what
    // would go beside it goes in it, last.
    if (prefabRootLevel({}) && at.size() == 1 && !m_scene.objects.empty())
        at = {0, static_cast<int>(m_scene.objects[0].children.size())};
    const ObjectPath parentPath(at.begin(), at.end() - 1);
    if (!childrenMut(parentPath)) return false;
    // Nothing goes into an instance: its children come from its prefab.
    if (!parentPath.empty() && (inInstance(parentPath) || !object(parentPath)->prefab.empty())) return false;
    execute(std::make_unique<StructureCommand>(at, std::move(obj), true));
    return true;
}

bool Document::removeObject(const ObjectPath& path) {
    if (!object(path) || inInstance(path) || prefabRootLevel(ObjectPath(path.begin(), path.end() - 1))) return false;
    execute(std::make_unique<StructureCommand>(path, splash::Object{}, false));
    return true;
}

}  // namespace editor
