#include "main_screen/main_screen_internal.h"

namespace mainscreen {

// The Add object picker. A new object goes right after the selection, as its
// sibling, or at the end of the scene when nothing is selected. It lands on
// the viewport's pivot, the point the camera orbits and frames on.
// A Terrain just added to `o`: its data file made unique in the scene and on
// disk, and written (flat) so the next new terrain does not take the name.
void placeNewTerrain(const editor::Document& doc, splash::Object& o) {
    if (!o.terrain) return;
    o.terrain->data = splash::uniqueTerrainData(doc.scene(), doc.projectRoot(), o.terrain->data);
    if (doc.projectRoot().empty()) return;
    try {
        splash::saveTerrainData(*o.terrain, doc.resolve(o.terrain->data));
    } catch (const std::exception& e) {
        std::fprintf(stderr, "terrain: %s\n", e.what());
    }
}

void addObjectPicker(State& st, editor::Document& doc, const viewport::Ps1View& view, ImVec2 pos) {
    const char* id = "##addobject";
    if (st.openAddObject) {
        st.openAddObject = false;
        st.pickQuery.clear();
        ImGui::OpenPopup(id);
    }
    if (!ImGui::IsPopupOpen(id)) return;
    const std::vector<editor::ObjectPreset>& ps = editor::presets();
    std::vector<std::pair<const char*, const char*>> keys;
    for (const editor::ObjectPreset& p : ps) keys.push_back({p.label, p.keywords});
    std::vector<int> order = editor::rank(st.pickQuery, keys);
    std::vector<PickerItem> items;
    for (int i : order) {
        ObjectLook look = ps[i].parts.empty() ? ObjectLook{icon::box, color::textDim} : lookOf(ps[i].parts.front());
        items.push_back({look.icon, look.color, ps[i].label, ps[i].blurb, nullptr});
    }
    int pick = picker(id, pos, 320, "Add object", &st.pickQuery, items);
    if (pick < 0) return;
    editor::ObjectPath at;
    if (const std::optional<editor::ObjectPath>& sel = doc.selection(); sel && doc.object(*sel)) {
        // After the selection; after its prefab instance when it is part of one.
        at = doc.inInstance(*sel) ? *doc.instanceRoot(*sel) : *sel;
        at.back() += 1;
    } else {
        at = {static_cast<int>(doc.scene().objects.size())};
    }
    const editor::ObjectPath parentPath(at.begin(), at.end() - 1);
    const splash::Object* parent = doc.object(parentPath);
    const std::vector<splash::Object>& siblings = parent ? parent->children : doc.scene().objects;
    splash::Object obj = editor::makeObject(ps[order[pick]], siblings);
    obj.transform.position = spawnPoint(view, doc, parentPath);
    placeNewTerrain(doc, obj);
    if (!doc.expanded(parentPath)) doc.toggleExpanded(parentPath);
    doc.insertObject(at, std::move(obj));
}

// The Model field's file dialog, answered on its own thread and picked up next frame.
std::string g_modelPicked;

editor::ObjectPath g_modelTarget;

void SDLCALL onModelPicked(void*, const char* const* files, int) {
    if (!files || !files[0]) return;
    std::lock_guard<std::mutex> lock(g_pickMutex);
    g_modelPicked = files[0];
}

void notify(State& st, std::string msg, bool bad) {
    st.notice = std::move(msg);
    st.noticeBad = bad;
    st.noticeUntil = ImGui::GetTime() + 8;
    st.noticeReveal.clear();
}

// Shows a project Lua file in the script editor.
void openScript(State& st, const editor::Document& doc, const std::string& projectPath) {
    std::string err;
    if (projectPath.empty() || !st.scripts.open(doc.resolve(projectPath), &err))
        notify(st, "Cannot open " + projectPath + ": " + err, true);
}

// View > Set up external editor (VS Code): the lua-language-server
// definitions and, when the project has none, a .luarc.json.
void setUpExternalEditor(State& st, const editor::Document& doc) {
    const editor::lua::ExternalEditorSetup r = editor::lua::setUpExternalEditor(doc.projectRoot());
    if (!r.error.empty()) {
        notify(st, "External editor setup failed: " + r.error, true);
        scriptLine(nullptr, "luadefs: setup failed: " + r.error);
        return;
    }
    notify(st,
           r.wroteLuarc
               ? "Wrote psxsplash.d.lua and .luarc.json: open the project folder in VS Code with the Lua extension"
               : "Wrote psxsplash.d.lua; kept the project's .luarc.json",
           false);
    scriptLine(nullptr,
               std::string("luadefs: wrote psxsplash.d.lua, .luarc.json ") + (r.wroteLuarc ? "written" : "kept"));
}

// A project opened with a psxsplash.d.lua older than this editor's gets the
// current one, without asking.
void refreshLuaDefinitions(const editor::Document& doc) {
    static unsigned seenLoad = ~0u;
    if (seenLoad == doc.loadId()) return;
    seenLoad = doc.loadId();
    if (doc.projectRoot().empty()) return;
    std::string err;
    if (editor::lua::refreshLuaDefinitions(doc.projectRoot(), &err))
        scriptLine(nullptr, "luadefs: rewrote stale psxsplash.d.lua");
    else if (!err.empty())
        scriptLine(nullptr, "luadefs: rewrite failed: " + err);
}

// Copy, Cut and Paste of objects through the system clipboard, as the text
// Document::copyObject writes. Menu, row menu and shortcuts share these.
// A command on `path` acts on the whole selection when `path` is one of
// several selected objects (#263), else on `path` alone.
std::vector<editor::ObjectPath> commandTargets(const editor::Document& doc, const editor::ObjectPath& path) {
    if (doc.selectionCount() > 1 && doc.isSelected(path)) return doc.selectedPaths();
    return {path};
}

void deleteObjects(editor::Document& doc, const editor::ObjectPath& path) {
    const std::vector<editor::ObjectPath> t = commandTargets(doc, path);
    if (t.size() > 1)
        doc.removeObjects(t);
    else
        doc.removeObject(path);
}

void duplicateObjects(editor::Document& doc, const editor::ObjectPath& path) {
    const std::vector<editor::ObjectPath> t = commandTargets(doc, path);
    if (t.size() > 1)
        doc.duplicateObjects(t);
    else
        doc.duplicateObject(path);
}

void copySelection(State& st, editor::Document& doc, const editor::ObjectPath& path) {
    const std::vector<editor::ObjectPath> t = commandTargets(doc, path);
    const std::string text = t.size() > 1 ? doc.copyObjects(t) : doc.copyObject(path);
    if (!text.empty() && !SDL_SetClipboardText(text.c_str()))
        notify(st, std::string("Cannot copy: ") + SDL_GetError(), true);
}

void cutSelection(State& st, editor::Document& doc, const editor::ObjectPath& path) {
    const std::vector<editor::ObjectPath> t = commandTargets(doc, path);
    // Several: the ones that can be removed (prefab content cannot).
    std::vector<editor::ObjectPath> go;
    for (const editor::ObjectPath& p : t)
        if (!doc.inInstance(p)) go.push_back(p);
    const std::string text = t.size() > 1 ? doc.copyObjects(go) : doc.copyObject(path);
    if (text.empty()) return;
    // Only removed once the clipboard holds it, so a failed copy loses nothing.
    if (!SDL_SetClipboardText(text.c_str())) {
        notify(st, std::string("Cannot cut: ") + SDL_GetError(), true);
        return;
    }
    if (t.size() > 1)
        doc.cutObjects(go);
    else
        doc.cutObject(path);
}

// A copied component goes through the system clipboard too, so it reaches
// another scene or another editor.
void copyComponent(State& st, const splash::Object& o, editor::ComponentKind k) {
    if (!SDL_SetClipboardText(editor::copyComponentText(o, k).c_str()))
        notify(st, std::string("Cannot copy: ") + SDL_GetError(), true);
    st.clipStale = true;
}

static std::string clipboardText() {
    char* raw = SDL_GetClipboardText();
    std::string text = raw ? raw : "";
    SDL_free(raw);
    return text;
}

// The component on the clipboard, or nullptr.
const editor::ComponentClip* copiedComponent(State& st) {
    if (st.clipStale) {
        st.clipStale = false;
        st.compClip = editor::readComponentText(clipboardText());
    }
    return st.compClip ? &*st.compClip : nullptr;
}

static std::string objectCount(size_t n) { return std::to_string(n) + (n == 1 ? " object" : " objects"); }

static void finishComponentPaste(State& st, editor::Document& doc, const std::vector<editor::ObjectPath>& paths,
                                 const editor::ComponentClip& clip) {
    const editor::Document::ComponentPaste p = doc.componentPaste(paths, clip);
    const int n = doc.pasteComponent(paths, clip);
    if (p.leftOut)
        notify(st,
               std::string("Pasted ") + editor::info(clip.kind).label + " on " + objectCount(size_t(n)) + ", " +
                   std::to_string(p.leftOut) + " left out: " + p.why,
               false);
}

// Pastes `clip` on the objects at `paths` that can take it, after a prompt
// when that replaces one.
static void pasteComponentOn(State& st, editor::Document& doc, const std::vector<editor::ObjectPath>& paths,
                             const editor::ComponentClip& clip) {
    const editor::Document::ComponentPaste p = doc.componentPaste(paths, clip);
    if (p.takes.empty())
        notify(st, std::string("Cannot paste ") + editor::info(clip.kind).label + ": " + p.why, true);
    else if (p.replaces)
        st.compAsk = State::ComponentAsk{clip, paths};
    else
        finishComponentPaste(st, doc, paths, clip);
}

// The inspector's Paste button for the copied component: greyed, with the
// reason in its tooltip, when none of `paths` can take it.
void pasteButton(State& st, editor::Document& doc, const std::vector<editor::ObjectPath>& paths,
                 const editor::ComponentClip& clip, ImRect r) {
    Fonts& f = fonts();
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const editor::Document::ComponentPaste p = doc.componentPaste(paths, clip);
    const bool on = !p.takes.empty();
    const std::string label = std::string("Paste ") + editor::info(clip.kind).label;
    const Hit h = interact("pastecomp", r);
    nameRect(on ? "obj.pastecomp" : "obj.pastecomp.off", r);
    const float hover = on ? h.hover : 0;
    dl->AddRect(r.Min, r.Max, hover > 0.5f ? color::accent : color::borderStrong, radius::card, 0, 1.0f);
    if (hover > 0) dl->AddRectFilled(r.Min, r.Max, rgb(0x8b7bff, (int)(28 * hover)), radius::card);
    // At Add component's size, or smaller and cut to fit for a long name.
    const float w = r.GetWidth() - space::sm * 2;
    const bool fits = measure(f.medium, type::body, label.c_str()).x <= w;
    textCentered(dl, r, f.medium, fits ? type::body : type::label, on ? color::textDim : color::textFaint,
                 fits ? label.c_str() : fitWidth(label, w).c_str());
    std::string tip = label;
    if (!on)
        tip = "Cannot paste " + std::string(editor::info(clip.kind).label) + ": " + p.why;
    else if (p.leftOut)
        tip += " on " + objectCount(p.takes.size()) + ". " + std::to_string(p.leftOut) + " left out: " + p.why;
    tooltip(tip.c_str());
    if (h.clicked && on) pasteComponentOn(st, doc, paths, clip);
}

// Replace or Cancel, for a paste on objects that have the component already.
void replaceComponentPrompt(State& st, editor::Document& doc) {
    if (!st.compAsk) return;
    const char* id = "##replacecomponent";
    if (!st.compAsk->opened) {
        st.compAsk->opened = true;
        ImGui::OpenPopup(id);
    }
    const float w = 420;
    if (!beginPromptModal(id, w)) {
        st.compAsk.reset();
        return;
    }
    const State::ComponentAsk ask = *st.compAsk;
    const editor::Document::ComponentPaste p = doc.componentPaste(ask.paths, ask.clip);
    Fonts& f = fonts();
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const ImVec2 o = ImGui::GetCursorScreenPos();
    const float inner = w - space::lg * 2;
    float y = o.y;
    text(dl, o, f.semibold, type::title, color::text,
         (std::string("Replace ") + editor::info(ask.clip.kind).label + "?").c_str());
    y += 26;
    const splash::Object* one = ask.paths.size() == 1 ? doc.object(ask.paths.front()) : nullptr;
    promptBody(dl, f, o.x, y, inner,
               one ? one->name + " already has one. The copied values replace its own."
                   : std::to_string(p.replaces) + " of the " + objectCount(ask.paths.size()) +
                         " already have one. The copied values replace theirs.");
    y += 16;
    const float rw = buttonWidth(nullptr, "Replace");
    nameRect("replacecomp.ok", ImRect(ImVec2(o.x + inner - rw, y), ImVec2(o.x + inner, y + size::field)));
    nameRect("replacecomp.cancel",
             ImRect(ImVec2(o.x, y), ImVec2(o.x + buttonWidth(nullptr, "Cancel"), y + size::field)));
    const bool ok = button("replace", ImVec2(o.x + inner - rw, y), nullptr, "Replace", ButtonKind::Primary) ||
                    ImGui::IsKeyPressed(ImGuiKey_Enter, false);
    const bool cancel = button("cancel", ImVec2(o.x, y), nullptr, "Cancel", ButtonKind::Ghost) ||
                        ImGui::IsKeyPressed(ImGuiKey_Escape, false);
    y += size::field + 6;
    ImGui::SetCursorScreenPos(o);
    ImGui::Dummy(ImVec2(inner, y - o.y));
    if (ok || cancel) {
        ImGui::CloseCurrentPopup();
        st.compAsk.reset();
        if (ok) finishComponentPaste(st, doc, ask.paths, ask.clip);
    }
    ImGui::EndPopup();
}

// Pastes right after `after`, or at the end of the top level when unset.
void pasteClipboard(State& st, editor::Document& doc, const std::optional<editor::ObjectPath>& after) {
    const std::string text = clipboardText();
    if (const std::optional<editor::ComponentClip> clip = editor::readComponentText(text)) {
        if (after)
            pasteComponentOn(st, doc, commandTargets(doc, *after), *clip);
        else
            notify(st, "Select an object to paste the component on", true);
        return;
    }
    // Copies step aside on the snap grid, by a quarter metre or the next line past it.
    const float grid = st.play.tools.snapSteps.move, least = editor::Document::kPasteStep;
    const float step = grid * std::max(1.f, std::ceil(least / grid - 0.001f));
    if (!doc.pasteObjects(text, after, step)) notify(st, "The clipboard does not hold SplashEdit objects", true);
}

static AssetSlot g_assetSlot = AssetSlot::Texture;

static editor::ObjectPath g_assetTarget;

// Lua and Clip from the multi-object inspector: every selected object.
static std::vector<editor::ObjectPath> g_assetTargets;

static int g_assetIndex = 0;

static std::vector<std::string> g_assetPicked;

static void SDLCALL onAssetPicked(void*, const char* const* files, int) {
    if (!files || !files[0]) return;
    std::lock_guard<std::mutex> lock(g_pickMutex);
    g_assetPicked.clear();
    for (const char* const* f = files; *f; ++f) g_assetPicked.emplace_back(*f);
}

void pickAsset(AssetSlot slot, const editor::ObjectPath& target, int index,
               const std::vector<editor::ObjectPath>& many) {
    {
        std::lock_guard<std::mutex> lock(g_pickMutex);
        g_assetSlot = slot;
        g_assetTarget = target;
        g_assetTargets = many;
        g_assetIndex = index;
    }
    static const SDL_DialogFileFilter images[] = {{"Images", "png;jpg;jpeg;bmp;tga;gif"}};
    static const SDL_DialogFileFilter lua[] = {{"Lua scripts", "lua"}};
    static const SDL_DialogFileFilter wav[] = {{"Audio (WAV, AIFF, MP3, Ogg, FLAC)", splash::kAudioExtensions}};
    static const SDL_DialogFileFilter anim[] = {{"Animation clips", "anim"}};
    static const SDL_DialogFileFilter models[] = {{"Models", "glb;gltf;fbx;obj;blend"}};
    const SDL_DialogFileFilter* filter = slot == AssetSlot::Texture || slot == AssetSlot::MemCardIcon ||
                                                 slot == AssetSlot::ShineTexture || slot == AssetSlot::DecalTexture
                                             ? images
                                         : slot == AssetSlot::Clip       ? wav
                                         : slot == AssetSlot::SkinClips  ? anim
                                         : slot == AssetSlot::ClipModels ? models
                                                                         : lua;
    ui::showOpenFileDialog(
        "asset", onAssetPicked, nullptr, filter, 1, nullptr,
        slot == AssetSlot::SkinClips || slot == AssetSlot::ClipModels || (slot == AssetSlot::MemCardIcon && index < 0));
}

// The skin's Add clips from model: the files' animations onto the object's
// skeleton (editor::addClipSources), one undo step, and what came of it in
// the status bar. Scripted runs print
//   skinclips: added <n> left <n> refused <n>, then a skinclips: line per file left out or warned about.
void addClipModels(State& st, editor::Document& doc, const editor::ObjectPath& target,
                   const std::vector<std::string>& files) {
    std::vector<std::filesystem::path> paths;
    for (const std::string& f : files) paths.push_back(fromUtf8(f));
    const editor::AddedClips a = editor::addClipSources(doc, target, paths);
    if (!a.error.empty()) {
        scriptLine(nullptr, "skinclips: error " + a.error);
        notify(st, "Can't add clips: " + a.error, true);
        return;
    }
    scriptLine(nullptr, "skinclips: added " + std::to_string(a.clips.size()) + " left " + std::to_string(a.left) +
                            " refused " + std::to_string(a.refused.size()));
    for (const std::string& r : a.refused) scriptLine(nullptr, "skinclips: refused " + r);
    for (const std::string& w : a.warnings) scriptLine(nullptr, "skinclips: warning " + w);
    std::string msg =
        a.clips.size() == 1 ? std::string("Added 1 clip") : "Added " + std::to_string(a.clips.size()) + " clips";
    if (a.left > 0)
        msg += "; " + std::to_string(a.left) + (a.left == 1 ? " clip" : " clips") +
               " did not fit, a skin plays at most " + std::to_string(splash::kSkinMaxClips);
    for (const std::string& r : a.refused) msg += ". Left out " + r;
    for (const std::string& w : a.warnings) msg += ". " + w;
    notify(st, msg, a.clips.empty() || !a.refused.empty());
}

// Sets `files` on the field `slot` of the object at `target` (or the scene's
// settings for the scene script and memory card icon) as one undo step; a
// skin's clips are replaced, or with `append` added to (up to 32). `index` is
// the memory card icon frame to replace, or -1 to append frames; for a
// Texture, the material to set (-1 is the first), the list grown to reach it.
// With `many` (Lua or Clip only), the file goes on every one of those objects
// as one undo step, and a clip leaves each object's clipName as it is.
void applyAssetFiles(State& st, editor::Document& doc, AssetSlot slot, const editor::ObjectPath& target,
                     const std::vector<std::string>& files, bool append, int index,
                     const std::vector<editor::ObjectPath>& many) {
    const bool sceneWide = slot == AssetSlot::SceneLua || slot == AssetSlot::MemCardIcon ||
                           slot == AssetSlot::UiTexture || slot == AssetSlot::UiFont ||
                           slot == AssetSlot::SpriteTexture;
    if (files.empty() || (!sceneWide && !doc.object(target))) return;
    if (slot == AssetSlot::ClipModels) {
        addClipModels(st, doc, target, files);
        return;
    }
    const char* folder = slot == AssetSlot::Texture || slot == AssetSlot::MemCardIcon || slot == AssetSlot::UiTexture ||
                                 slot == AssetSlot::SpriteTexture || slot == AssetSlot::ShineTexture ||
                                 slot == AssetSlot::DecalTexture
                             ? "textures"
                         : slot == AssetSlot::Clip      ? "audio"
                         : slot == AssetSlot::SkinClips ? "anims"
                         : slot == AssetSlot::UiFont    ? "fonts"
                                                        : "scripts";
    std::vector<std::string> paths;
    for (const std::string& file : files) {
        editor::AdoptedAsset a = editor::adoptAsset(doc.projectRoot(), fromUtf8(file), folder);
        if (!a.error.empty()) {
            notify(st, "Could not use " + utf8(fromUtf8(file).filename()) + ": " + a.error, true);
            return;
        }
        paths.push_back(a.path);
    }
    std::string note;
    if (slot == AssetSlot::SkinClips && paths.size() > size_t(splash::kSkinMaxClips)) {
        const std::string most = std::to_string(splash::kSkinMaxClips);
        note = "Kept the first " + most + " of " + std::to_string(paths.size()) + " clips; a skin plays at most " +
               most + ".";
        paths.resize(16);
    }
    const std::string& first = paths.front();
    if (slot == AssetSlot::SceneLua) {
        doc.editSettings([&](splash::SceneSettings& s) { s.script = first; });
        doc.refreshAssets(paths);
        return;
    }
    if (slot == AssetSlot::UiTexture) {
        if (target.size() == 2)
            editor::uic::editElement(doc, target[0], target[1], [&](splash::UIElement& el) { el.texture = first; });
        doc.refreshAssets(paths);
        return;
    }
    if (slot == AssetSlot::SpriteTexture) {
        if (index >= 0 && size_t(index) < doc.scene().spriteSheets.size())
            editor::editSpriteSheet(doc, index, [&](splash::SpriteSheet& e) { e.texture = first; });
        doc.refreshAssets(paths);
        return;
    }
    if (slot == AssetSlot::UiFont) {
        editor::uic::editFont(doc, index, [&](splash::UIFont& x) { editor::uic::setFontFile(x, first); });
        doc.refreshAssets(paths);
        return;
    }
    if (slot == AssetSlot::MemCardIcon) {
        const size_t have = doc.scene().settings.memCard.icons.size();
        if (index < 0 && have + paths.size() > splash::kMemCardIconsMax) {
            const size_t room = have < splash::kMemCardIconsMax ? splash::kMemCardIconsMax - have : 0;
            notify(st,
                   "Kept " + std::to_string(room) + " of " + std::to_string(paths.size()) +
                       " images; an icon has at most 3 frames.",
                   false);
            paths.resize(room);
            if (paths.empty()) return;
        }
        doc.editSettings([&](splash::SceneSettings& s) {
            std::vector<std::string>& icons = s.memCard.icons;
            if (index < 0)
                icons.insert(icons.end(), paths.begin(), paths.end());
            else if (size_t(index) < icons.size())
                icons[size_t(index)] = paths.front();
            else
                icons.push_back(paths.front());
        });
        doc.refreshAssets(paths);
        return;
    }
    if (!many.empty() && (slot == AssetSlot::Lua || slot == AssetSlot::Clip)) {
        doc.editMany(many, [&](splash::Object& o) {
            if (slot == AssetSlot::Lua && o.script) o.script->lua = first;
            if (slot == AssetSlot::Clip && o.audio) o.audio->clip = first;
        });
        doc.endMerge();
        doc.refreshAssets(paths);
        return;
    }
    doc.edit(target, [&](splash::Object& o) {
        switch (slot) {
            case AssetSlot::Texture:
                if (!o.mesh) return;
                if (o.mesh->materials.size() <= size_t(std::max(index, 0)))
                    o.mesh->materials.resize(size_t(std::max(index, 0)) + 1);
                o.mesh->materials[size_t(std::max(index, 0))].texture = first;
                break;
            case AssetSlot::ShineTexture:
                if (!o.mesh) return;
                if (o.mesh->materials.size() <= size_t(std::max(index, 0)))
                    o.mesh->materials.resize(size_t(std::max(index, 0)) + 1);
                o.mesh->materials[size_t(std::max(index, 0))].shine.texture = first;
                break;
            case AssetSlot::Lua:
                if (o.script) o.script->lua = first;
                break;
            case AssetSlot::TriggerLua:
                if (o.trigger) o.trigger->lua = first;
                break;
            case AssetSlot::Clip:
                if (!o.audio) return;
                o.audio->clip = first;
                if (o.audio->clipName.empty()) o.audio->clipName = utf8(fromUtf8(first).stem());
                break;
            case AssetSlot::SkinClips:
                if (!o.skin) return;
                if (!append) o.skin->clips = paths;
                for (const std::string& p : append ? paths : std::vector<std::string>{})
                    if (o.skin->clips.size() < size_t(splash::kSkinMaxClips) &&
                        std::find(o.skin->clips.begin(), o.skin->clips.end(), p) == o.skin->clips.end())
                        o.skin->clips.push_back(p);
                // Model files whose clips the new list left out stop being clip sources.
                editor::pruneClipSources(doc.projectRoot(), o.mesh ? o.mesh->mesh : std::string(), *o.skin);
                break;
            case AssetSlot::DecalTexture:
                if (o.decal) o.decal->texture = first;
                break;
            case AssetSlot::SceneLua:
            case AssetSlot::MemCardIcon:
            case AssetSlot::UiTexture:
            case AssetSlot::ClipModels:
            case AssetSlot::UiFont:
            case AssetSlot::SpriteTexture:
                break;
        }
    });
    doc.endMerge();
    doc.refreshAssets(paths);
    if (!note.empty()) notify(st, note, false);
}

void applyPickedAssets(State& st, editor::Document& doc) {
    std::vector<std::string> files;
    AssetSlot slot;
    editor::ObjectPath target;
    std::vector<editor::ObjectPath> many;
    int index;
    {
        std::lock_guard<std::mutex> lock(g_pickMutex);
        files.swap(g_assetPicked);
        slot = g_assetSlot;
        target = g_assetTarget;
        many = g_assetTargets;
        index = g_assetIndex;
    }
    applyAssetFiles(st, doc, slot, target, files, false, index, many);
}

// Whether the asset field `slot` (an AssetSlot, or -1 for the Model field)
// takes a file of type `t` from the Project panel; `path` tells a bitmap
// font's .png from other images.
bool slotTakes(int slot, editor::AssetType t, const std::string& path) {
    using T = editor::AssetType;
    if (slot < 0) return t == T::Model || t == T::Mesh;
    switch (static_cast<AssetSlot>(slot)) {
        case AssetSlot::Texture:
            return t == T::Texture;
        case AssetSlot::Lua:
        case AssetSlot::TriggerLua:
        case AssetSlot::SceneLua:
            return t == T::Script;
        case AssetSlot::Clip:
            return t == T::Audio;
        case AssetSlot::SkinClips:
            return t == T::Animation;
        case AssetSlot::ClipModels:
            return t == T::Model;
        case AssetSlot::MemCardIcon:
        case AssetSlot::UiTexture:
        case AssetSlot::SpriteTexture:
        case AssetSlot::ShineTexture:
        case AssetSlot::DecalTexture:
            return t == T::Texture;
        case AssetSlot::UiFont:
            return t == T::Font || (t == T::Texture && editor::uic::isBitmapFontFile(path));
    }
    return false;
}

// An inspector asset field that also takes a file dragged from the Project
// panel: a drop target where it shows (not in a folded section), outlined
// while a file it takes is dragged, strongly under the pointer.
void slotTarget(State& st, int slot, const editor::ObjectPath& path, ImRect r, ImRect shown, int index,
                const std::vector<editor::ObjectPath>& many) {
    if (shown.GetWidth() <= 0 || shown.GetHeight() <= 0) return;
    st.assetSlots.push_back({shown, slot, path, index, many});
    if (const editor::AssetEntry* e = st.assets.dragging(); e && slotTakes(slot, e->type, e->path)) {
        const bool over = shown.Contains(ImGui::GetIO().MousePos);
        ImGui::GetWindowDrawList()->AddRect(r.Min - ImVec2(1, 1), r.Max + ImVec2(1, 1),
                                            over ? color::accent : color::accentSoft, radius::field + 1, 0,
                                            over ? 2.0f : 1.5f);
    }
}

// The file field a slot edits (an AssetSlot, or -1 for the Model field);
// none for Add clips from model, which adds files rather than showing one.
static std::optional<editor::AssetField> slotAssetField(int slot) {
    using F = editor::AssetField;
    if (slot < 0) return F::Model;
    switch (static_cast<AssetSlot>(slot)) {
        case AssetSlot::Texture:
            return F::Texture;
        case AssetSlot::Lua:
            return F::Lua;
        case AssetSlot::TriggerLua:
            return F::TriggerLua;
        case AssetSlot::Clip:
            return F::Clip;
        case AssetSlot::SkinClips:
            return F::SkinClips;
        case AssetSlot::SceneLua:
            return F::SceneLua;
        case AssetSlot::MemCardIcon:
            return F::MemCardIcon;
        case AssetSlot::UiTexture:
        case AssetSlot::ClipModels:
        case AssetSlot::UiFont:
        case AssetSlot::SpriteTexture:
        case AssetSlot::ShineTexture:
        case AssetSlot::DecalTexture:
            break;
    }
    return std::nullopt;
}

// What a file field's right-click menu asked for (#323), but Browse, which
// the caller handles as a left click: Show in Project selects the file in the
// Project panel, Show in file explorer opens its folder, Clear sets the field
// to None as one undo step (not offered for a Model or a skin's Clips: see
// editor::assetFieldClearable). Scripted runs print
//   assetfield: <name> <project|explorer|clear> <file>.
// Returns whether the caller should open its picker.
bool assetAction(State& st, editor::Document& doc, ui::AssetAction a, const char* name, int slot,
                 const editor::ObjectPath& path, int index, const std::vector<editor::ObjectPath>& many) {
    if (a == ui::AssetAction::Clicked || a == ui::AssetAction::Browse) return true;
    const std::optional<editor::AssetField> field = slotAssetField(slot);
    if (a == ui::AssetAction::None || !field) return false;
    std::string file = editor::assetFieldFile(doc, *field, path, index);
    // The multi-object inspector: the first of them with a file.
    for (size_t i = 0; file.empty() && i < many.size(); i++) file = editor::assetFieldFile(doc, *field, many[i], index);
    if (file.empty()) return false;
    const std::string who = std::string("assetfield: ") + (name ? name : "?");
    if (a == ui::AssetAction::ShowInProject) {
        scriptLine(nullptr, who + " project " + file);
        st.bottomTab = State::BottomTab::Project;
        if (projectOut(st)) st.raisePanel[size_t(editor::DetachPanel::Project)] = true;
        st.assets.reveal(file);
    } else if (a == ui::AssetAction::ShowInExplorer) {
        scriptLine(nullptr, who + " explorer " + file);
        revealInFolder(doc.projectRoot() / fromUtf8(file));
    } else if (a == ui::AssetAction::Clear) {
        if (editor::clearAssetField(doc, *field, path, index, many)) scriptLine(nullptr, who + " clear " + file);
    }
    return false;
}

// An asset field that takes a file dropped from the Project panel and, with
// a `name`, has the right-click menu (named <name>.menu/...). Returns true on
// a click or Browse: the caller opens its picker. Scripted runs print
//   assetfield: <name> shows <shown>
// when what it shows changes.
bool slotField(State& st, editor::Document& doc, int slot, const editor::ObjectPath& path, const char* id,
               const char* name, ImRect r, const char* ic, ImU32 iconColor, const char* shownName, const char* meta,
               int index, const std::vector<editor::ObjectPath>& many) {
    const std::optional<editor::AssetField> field = name ? slotAssetField(slot) : std::nullopt;
    bool hasFile = false;
    if (field) {
        hasFile = !editor::assetFieldFile(doc, *field, path, index).empty();
        // The multi-object inspector: any of them with a file.
        for (const editor::ObjectPath& p : many)
            hasFile = hasFile || !editor::assetFieldFile(doc, *field, p, index).empty();
    }
    if (name) {
        nameRect(name, r);
        scriptLine((std::string("assetfield.") + name).c_str(),
                   std::string("assetfield: ") + name + " shows " + shownName);
    }
    const ui::AssetAction a =
        assetField(id, r, ic, iconColor, shownName, meta, name, hasFile, field && editor::assetFieldClearable(*field));
    ImDrawList* dl = ImGui::GetWindowDrawList();
    ImRect shown = r;
    shown.ClipWith(ImRect(dl->GetClipRectMin(), dl->GetClipRectMax()));
    slotTarget(st, slot, path, r, shown, index, many);
    return assetAction(st, doc, a, name, slot, path, index, many);
}

// The inspector's New blocks and New Lua: writes scripts/<name>.blocks or
// .lua from a starter, sets it on the object's Script component (its Trigger
// component with `trigger`, the scene's script when `object` is null) as one
// undo step and opens it in the block or script editor. An object with an
// Interactable gets the starter with onInteract(self). With `addScript` the
// object's Script component is added in the same undo step.
void newScript(State& st, editor::Document& doc, const editor::ObjectPath* object, editor::ScriptLanguage lang,
               bool trigger, bool addScript) {
    const splash::Object* o = object ? doc.object(*object) : nullptr;
    if (object && (!o || !(trigger ? o->trigger.has_value() : o->script.has_value() || addScript))) return;
    const editor::ScriptKind kind = !o                ? editor::ScriptKind::Scene
                                    : trigger         ? editor::ScriptKind::Trigger
                                    : o->interactable ? editor::ScriptKind::Interactable
                                                      : editor::ScriptKind::Object;
    editor::NewScript ns = editor::createScript(doc.projectRoot(), o ? o->name : doc.sceneStem(), kind, lang);
    if (!ns.error.empty()) {
        notify(st, "Cannot create a script: " + ns.error, true);
        return;
    }
    if (o) {
        doc.edit(*object, [&](splash::Object& ob) {
            if (trigger) {
                ob.trigger->lua = ns.path;
            } else {
                if (!ob.script) ob.script.emplace();
                ob.script->lua = ns.path;
            }
        });
        doc.endMerge();
    } else {
        doc.editSettings([&](splash::SceneSettings& s) { s.script = ns.path; });
    }
    doc.refreshAssets({ns.path});
    openScript(st, doc, ns.path);
}

// New blocks and New Lua, side by side from `at`, moved left as far as it
// takes to end by `right`. The language of the one clicked, if one was.
std::optional<editor::ScriptLanguage> newScriptButtons(const char* blocksId, const char* luaId, ImVec2 at, float right,
                                                       const char* blocksTip, const char* luaTip) {
    const float pair = buttonWidth(icon::plus, "New blocks") + space::xs + buttonWidth(icon::plus, "New Lua");
    at.x = std::min(at.x, std::floor(right - pair));
    std::optional<editor::ScriptLanguage> clicked;
    float bw = 0;
    if (button(blocksId, at, icon::plus, "New blocks", ButtonKind::Secondary, &bw, blocksTip))
        clicked = editor::ScriptLanguage::Blocks;
    if (button(luaId, ImVec2(at.x + bw + space::xs, at.y), icon::plus, "New Lua", ButtonKind::Secondary, nullptr,
               luaTip))
        clicked = editor::ScriptLanguage::Lua;
    return clicked;
}

}  // namespace mainscreen
