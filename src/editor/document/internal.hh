#pragma once

// Helpers shared by the Document implementation files. Not part of the public API.

#include <memory>
#include <optional>
#include <vector>

#include "editor/document.hh"

namespace editor::document_detail {

std::optional<ObjectPath> shifted(ObjectPath p, const ObjectPath& at, int delta);
splash::Object shallowCopy(splash::Object& o);
void assignShallow(splash::Object& dst, const splash::Object& src);
splash::Quat mulQ(splash::Quat a, splash::Quat b);

// World position, rotation and lossy scale composed the way splash::flatten does.
struct World {
    splash::Vec3 pos;
    splash::Quat rot;
    splash::Vec3 scale{1, 1, 1};
    splash::Mat34 m = splash::Mat34::trs({}, {}, {1, 1, 1});
};

World worldOf(const Document& doc, const ObjectPath& path);
splash::Transform localUnder(const World& p, const World& w);

class EditCommand : public Command {
  public:
    EditCommand(ObjectPath path, splash::Object before, splash::Object after, std::string key)
        : m_path(std::move(path)), m_before(std::move(before)), m_after(std::move(after)), m_key(std::move(key)) {}
    void apply(Document& doc) override { set(doc, m_after); }
    void revert(Document& doc) override { set(doc, m_before); }
    bool merge(const Command& next) override {
        auto* n = dynamic_cast<const EditCommand*>(&next);
        if (!n || m_key.empty() || n->m_key != m_key || n->m_path != m_path) return false;
        m_after = n->m_after;
        return true;
    }

  private:
    void set(Document& doc, const splash::Object& v) {
        if (splash::Object* o = doc.objectMut(m_path)) assignShallow(*o, v);
    }
    ObjectPath m_path;
    splash::Object m_before, m_after;
    std::string m_key;
};

// Several commands that undo and redo as one step.
class GroupCommand : public Command {
  public:
    explicit GroupCommand(std::vector<std::unique_ptr<Command>> parts) : m_parts(std::move(parts)) {}
    // A keyed group of edits (editMany with a merge key) on `paths`: a later
    // one with the same key on the same paths folds into it, part by part.
    GroupCommand(std::vector<std::unique_ptr<Command>> parts, std::string key, std::vector<ObjectPath> paths)
        : m_parts(std::move(parts)), m_key(std::move(key)), m_paths(std::move(paths)) {}
    void apply(Document& doc) override {
        for (auto& c : m_parts) c->apply(doc);
    }
    void revert(Document& doc) override {
        for (auto it = m_parts.rbegin(); it != m_parts.rend(); ++it) (*it)->revert(doc);
    }
    bool merge(const Command& next) override {
        auto* n = dynamic_cast<const GroupCommand*>(&next);
        if (!n || m_key.empty() || n->m_key != m_key || n->m_paths != m_paths || n->m_parts.size() != m_parts.size())
            return false;
        // Every part is an EditCommand with this key on the same path, so each merges.
        for (size_t i = 0; i < m_parts.size(); ++i)
            if (!m_parts[i]->merge(*n->m_parts[i])) return false;
        return true;
    }

  private:
    std::vector<std::unique_ptr<Command>> m_parts;
    std::string m_key;
    std::vector<ObjectPath> m_paths;
};

// The selection as part of a batch: with `restore` (at the batch's front)
// undo puts it back; without (at the end) do and redo set it.
class SelectionCommand : public Command {
  public:
    SelectionCommand(std::optional<ObjectPath> primary, std::vector<ObjectPath> more, bool restore)
        : m_primary(std::move(primary)), m_more(std::move(more)), m_restore(restore) {}
    void apply(Document& doc) override {
        if (!m_restore) doc.selectMany(m_primary, m_more);
    }
    void revert(Document& doc) override {
        if (m_restore) doc.selectMany(m_primary, m_more);
    }

  private:
    std::optional<ObjectPath> m_primary;
    std::vector<ObjectPath> m_more;
    bool m_restore;
};

class SettingsCommand : public Command {
  public:
    SettingsCommand(splash::SceneSettings before, splash::SceneSettings after, std::string key)
        : m_before(std::move(before)), m_after(std::move(after)), m_key(std::move(key)) {}
    void apply(Document& doc) override { doc.settingsMut() = m_after; }
    void revert(Document& doc) override { doc.settingsMut() = m_before; }
    bool merge(const Command& next) override {
        auto* n = dynamic_cast<const SettingsCommand*>(&next);
        if (!n || m_key.empty() || n->m_key != m_key) return false;
        m_after = n->m_after;
        return true;
    }

  private:
    splash::SceneSettings m_before, m_after;
    std::string m_key;
};

class SpriteSheetsCommand : public Command {
  public:
    // `canvases`: the UI canvases before and after when a rename carried the
    // sheet field of the UI images that name the sheet (else not touched);
    // `tileset`: the tilemap's tileset name before and after, the same way.
    SpriteSheetsCommand(std::vector<splash::SpriteSheet> before, std::vector<splash::SpriteSheet> after,
                        std::string key,
                        std::optional<std::pair<std::vector<splash::UICanvas>, std::vector<splash::UICanvas>>> canvases,
                        std::optional<std::pair<std::string, std::string>> tileset = {})
        : m_before(std::move(before)),
          m_after(std::move(after)),
          m_key(std::move(key)),
          m_canvases(std::move(canvases)),
          m_tileset(std::move(tileset)) {}
    void apply(Document& doc) override {
        doc.sceneMut().spriteSheets = m_after;
        if (m_canvases) doc.sceneMut().canvases = m_canvases->second;
        if (m_tileset && doc.sceneMut().tilemap) doc.sceneMut().tilemap->tileset = m_tileset->second;
    }
    void revert(Document& doc) override {
        doc.sceneMut().spriteSheets = m_before;
        if (m_canvases) doc.sceneMut().canvases = m_canvases->first;
        if (m_tileset && doc.sceneMut().tilemap) doc.sceneMut().tilemap->tileset = m_tileset->first;
    }
    bool merge(const Command& next) override {
        auto* n = dynamic_cast<const SpriteSheetsCommand*>(&next);
        if (!n || m_key.empty() || n->m_key != m_key) return false;
        m_after = n->m_after;
        if (n->m_canvases) {
            if (m_canvases)
                m_canvases->second = n->m_canvases->second;
            else
                m_canvases = n->m_canvases;
        }
        if (n->m_tileset) {
            if (m_tileset)
                m_tileset->second = n->m_tileset->second;
            else
                m_tileset = n->m_tileset;
        }
        return true;
    }

  private:
    std::vector<splash::SpriteSheet> m_before, m_after;
    std::string m_key;
    std::optional<std::pair<std::vector<splash::UICanvas>, std::vector<splash::UICanvas>>> m_canvases;
    std::optional<std::pair<std::string, std::string>> m_tileset;
};

// The scene's tilemap before and after (nullopt: none).
class TilemapCommand : public Command {
  public:
    TilemapCommand(std::optional<splash::Tilemap> before, std::optional<splash::Tilemap> after, std::string key)
        : m_before(std::move(before)), m_after(std::move(after)), m_key(std::move(key)) {}
    void apply(Document& doc) override { doc.sceneMut().tilemap = m_after; }
    void revert(Document& doc) override { doc.sceneMut().tilemap = m_before; }
    bool merge(const Command& next) override {
        auto* n = dynamic_cast<const TilemapCommand*>(&next);
        if (!n || m_key.empty() || n->m_key != m_key) return false;
        m_after = n->m_after;
        return true;
    }

  private:
    std::optional<splash::Tilemap> m_before, m_after;
    std::string m_key;
};

// Inserts (forward) or removes (inverse) one object with its subtree.
class StructureCommand : public Command {
  public:
    StructureCommand(ObjectPath path, splash::Object obj, bool insert)
        : m_path(std::move(path)), m_obj(std::move(obj)), m_insert(insert) {}
    void apply(Document& doc) override { m_insert ? insert(doc) : remove(doc); }
    void revert(Document& doc) override { m_insert ? remove(doc) : insert(doc); }

  private:
    void insert(Document& doc) {
        std::vector<splash::Object>* level = doc.childrenMut(ObjectPath(m_path.begin(), m_path.end() - 1));
        if (!level) return;
        size_t i = std::min(static_cast<size_t>(m_path.back()), level->size());
        level->insert(level->begin() + static_cast<std::ptrdiff_t>(i), m_obj);
        doc.shiftPaths(m_path, +1);
        doc.recount();
        doc.select(m_path);
    }
    void remove(Document& doc) {
        std::vector<splash::Object>* level = doc.childrenMut(ObjectPath(m_path.begin(), m_path.end() - 1));
        if (!level || static_cast<size_t>(m_path.back()) >= level->size()) return;
        auto it = level->begin() + m_path.back();
        m_obj = std::move(*it);  // keeps the object as it is now for the inverse
        level->erase(it);
        doc.shiftPaths(m_path, -1);
        doc.recount();
    }
    ObjectPath m_path;
    splash::Object m_obj;
    bool m_insert;
};

// Swaps one object with its subtree for another.
class TreeCommand : public Command {
  public:
    TreeCommand(ObjectPath path, splash::Object before, splash::Object after)
        : m_path(std::move(path)), m_before(std::move(before)), m_after(std::move(after)) {}
    void apply(Document& doc) override { set(doc, m_after); }
    void revert(Document& doc) override { set(doc, m_before); }

  private:
    void set(Document& doc, const splash::Object& v) {
        splash::Object* o = doc.objectMut(m_path);
        if (!o) return;
        *o = v;
        for (std::optional<ObjectPath> p : {doc.selection(), doc.pinned()}) {
            if (!p || p->size() <= m_path.size() || !std::equal(m_path.begin(), m_path.end(), p->begin()) ||
                doc.object(*p))
                continue;
            if (p == doc.selection()) doc.selectMany(m_path, doc.moreSelected());
            if (p == doc.pinned()) doc.pin(m_path);
        }
        doc.recount();
    }
    ObjectPath m_path;
    splash::Object m_before, m_after;
};

// Moves one object with its subtree from `from` to `to` (a path in the tree
// as it is once the object has been taken out), swapping its transform.
class MoveCommand : public Command {
  public:
    MoveCommand(ObjectPath from, ObjectPath to, splash::Transform before, splash::Transform after)
        : m_from(std::move(from)), m_to(std::move(to)), m_before(before), m_after(after) {}
    void apply(Document& doc) override { move(doc, m_from, m_to, m_after); }
    void revert(Document& doc) override { move(doc, m_to, m_from, m_before); }

  private:
    static void move(Document& doc, const ObjectPath& a, const ObjectPath& b, const splash::Transform& t) {
        std::vector<splash::Object>* src = doc.childrenMut(ObjectPath(a.begin(), a.end() - 1));
        if (!src || static_cast<size_t>(a.back()) >= src->size()) return;
        const bool pinned = doc.pinned() && *doc.pinned() == a;
        splash::Object obj = std::move((*src)[a.back()]);
        src->erase(src->begin() + a.back());
        doc.shiftPaths(a, -1);
        std::vector<splash::Object>* dst = doc.childrenMut(ObjectPath(b.begin(), b.end() - 1));
        if (!dst) return;
        obj.transform = t;
        size_t i = std::min(static_cast<size_t>(b.back()), dst->size());
        dst->insert(dst->begin() + static_cast<std::ptrdiff_t>(i), std::move(obj));
        doc.shiftPaths(b, +1);
        doc.select(b);
        if (pinned) doc.pin(b);
    }
    ObjectPath m_from, m_to;
    splash::Transform m_before, m_after;
};

}  // namespace editor::document_detail
