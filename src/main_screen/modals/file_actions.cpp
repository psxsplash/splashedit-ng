#include "main_screen/main_screen_internal.h"
#include "project_file.hh"

namespace mainscreen {

static void buildDisc(State& st, const editor::Document& doc, std::filesystem::path bin) {
    State::Play& p = st.play;
    if (bin.extension() != ".bin") bin += ".bin";
    p.discOut = bin;
    std::vector<std::filesystem::path> files = editor::buildScenes(doc.projectRoot(), openSceneFile(doc));
    p.built = {};
    p.discLaunch = launchOf(files, openSceneFile(doc));
    p.disc =
        std::async(std::launch::async,
                   [files = std::move(files), open = openSceneFile(doc), scene = doc.scene(), root = doc.projectRoot(),
                    engine = editor::withDefaults(p.tools, p.bundleDir).disc, bin, title = doc.sceneStem()] {
                       editor::BuildScenes b = editor::loadBuildScenes(root, files, open, scene);
                       if (!b.errors.empty()) {
                           splash::DiscResult r;
                           r.exported.errors = std::move(b.errors);
                           return r;
                       }
                       const splash::DiscSettings ds = editor::loadDiscSettings(root);
                       std::string logoNote;
                       const std::filesystem::path exe = editor::discEngineFor(engine, ds.bootLogo, &logoNote);
                       splash::DiscResult r = splash::exportDisc(b.pointers(), root, exe, bin, title, b.names,
                                                                 editor::loadVramSettings(root), ds);
                       if (r.exported.ok() && !logoNote.empty()) r.exported.warnings.push_back(logoNote);
                       if (const std::string n = editor::engineLoaderNote(r.exported.stats.engine, exe, true);
                           r.exported.ok() && !n.empty())
                           r.exported.warnings.push_back(n);
                       return r;
                   });
}

void startExport(State& st, const editor::Document& doc) {
    State::Play& p = st.play;
    if (p.disc.valid() || doc.projectRoot().empty()) return;
    if (!editor::missingDiscTools(editor::withDefaults(p.tools, p.bundleDir)).empty()) {
        p.openSetup = true;
        p.setupFor = 1;
        return;
    }
    if (!p.exportTo.empty()) {
        buildDisc(st, doc, p.exportTo);
        return;
    }
    // Named after the project's disc (its volume name), not the open scene.
    const std::string loc =
        utf8(doc.projectRoot() / fromUtf8(editor::exportFileStem(doc.projectRoot(), doc.sceneStem()) + ".bin"));
    ui::showSaveFileDialog("export", onFilePicked, reinterpret_cast<void*>(static_cast<intptr_t>(FileAsk::ExportDisc)),
                           kDiscFilter, 1, loc.c_str());
}

// Opens the folder holding `file` in the system file manager.
void revealInFolder(const std::filesystem::path& file) {
    scriptLine(nullptr, "reveal: " + utf8(file));
    SDL_OpenURL(editor::fileUrl(file.parent_path()).c_str());
}

// Reports a finished Export in the status bar, with a link to its folder.
void updateExport(State& st) {
    State::Play& p = st.play;
    if (!p.disc.valid() || p.disc.wait_for(std::chrono::seconds(0)) != std::future_status::ready) return;
    splash::DiscResult r = p.disc.get();
    reportBuild(st, "Export", p.discLaunch, r.exported);
    if (!r.exported.ok()) {
        notify(st, editor::buildFailure("Export failed", r.exported), true);
        return;
    }
    char size[32];
    std::snprintf(size, sizeof size, "%.1f MB", r.disc.sectors * double(splash::kRawSectorSize) / (1024.0 * 1024.0));
    std::filesystem::path cue = p.discOut;
    cue.replace_extension(".cue");
    notify(st, "Disc image written: " + utf8(p.discOut.filename()) + " + " + utf8(cue.filename()) + " (" + size + ")",
           false);
    st.noticeReveal = p.discOut;
    st.noticeUntil = ImGui::GetTime() + 20;
    p.discWritten = p.discOut;
}

// What a project's standalone player is called: the game name in player.json,
// else its folder's name, else the open scene's.
static std::string playerTitle(const editor::Document& doc) {
    if (std::string n = editor::loadPlayerSettings(doc.projectRoot()).name; !n.empty()) return n;
    const std::string name = utf8(doc.projectRoot().filename());
    return name.empty() ? doc.sceneStem() : name;
}

// Why Export Standalone Player is off, or "" when it can run.
std::string playerExportOff(const State& st) {
    splash::ReduxInstall ri;
    std::string error;
    if (!splash::findReduxInstall(editor::withDefaults(st.play.tools, st.play.bundleDir).redux, ri, error))
        return "Needs pcsx-redux: " + error +
               ". The player copies the pcsx-redux Play uses, so it runs on this system only.";
    return {};
}

// Why Export for the Web is off, or "" when it can run.
std::string webExportOff(const State& st) {
    if (editor::withDefaults(st.play.tools, st.play.bundleDir).reduxWeb.empty())
        return "Needs a pcsx-redux web build: set its folder (pcsx-redux.js, .wasm, .data, enable-threads.js) in Build "
               "> Tools.";
    return {};
}

// The disc as Export builds it, in a scratch folder, then the player folder
// around it (splash::writePlayer), or with `web` the web export
// (splash::writeWeb; with `link` too splash::writeWebLink), in the background.
static void buildPlayer(State& st, const editor::Document& doc, const std::filesystem::path& out, bool web = false,
                        bool link = false) {
    State::Play& p = st.play;
    web = web || link;
    p.playerOut = out;
    p.playerWeb = web;
    p.playerLink = link;
    std::vector<std::filesystem::path> files = editor::buildScenes(doc.projectRoot(), openSceneFile(doc));
    p.built = {};
    p.playerLaunch = launchOf(files, openSceneFile(doc));
    const editor::PlayTools tools = editor::withDefaults(p.tools, p.bundleDir);
    p.player = std::async(std::launch::async, [files = std::move(files), open = openSceneFile(doc), scene = doc.scene(),
                                               root = doc.projectRoot(), engine = tools.disc,
                                               redux = web ? tools.reduxWeb : tools.redux, out,
                                               title = playerTitle(doc), web, link,
                                               stub = p.bundleDir.empty() ? std::filesystem::path()
                                                                          : p.bundleDir / splash::kLauncherStub] {
        State::Play::PlayerExport x;
        if (const std::string e = web ? splash::webDirError(out) : splash::playerDirError(out); !e.empty()) {
            x.disc.exported.errors.push_back(e);
            return x;
        }
        editor::BuildScenes b = editor::loadBuildScenes(root, files, open, scene);
        if (!b.errors.empty()) {
            x.disc.exported.errors = std::move(b.errors);
            return x;
        }
        std::error_code ec;
        const std::filesystem::path scratch =
            std::filesystem::temp_directory_path(ec) / ("splashedit-player-" + std::to_string(std::random_device()()));
        std::filesystem::create_directories(scratch, ec);
        const splash::DiscSettings ds = editor::loadDiscSettings(root);
        std::string logoNote;
        const std::filesystem::path exe = editor::discEngineFor(engine, ds.bootLogo, &logoNote);
        const std::filesystem::path bin = scratch / fromUtf8(splash::playerFileName(title, true) + ".bin");
        x.disc = splash::exportDisc(b.pointers(), root, exe, bin, title, b.names, editor::loadVramSettings(root), ds);
        if (x.disc.exported.ok() && !logoNote.empty()) x.disc.exported.warnings.push_back(logoNote);
        if (const std::string n = editor::engineLoaderNote(x.disc.exported.stats.engine, exe, true);
            x.disc.exported.ok() && !n.empty())
            x.disc.exported.warnings.push_back(n);
        if (x.disc.exported.ok() && web) {
            if (std::string e = link ? splash::writeWebLink(bin, out, title) : splash::writeWeb(bin, redux, out, title);
                !e.empty())
                x.disc.exported.errors.push_back(std::move(e));
            x.launcher = out / "index.html";
        } else if (x.disc.exported.ok()) {
            // player.json: the name, the launcher's icon and details, pcsx-redux's settings.
            splash::PlayerOptions opt;
            const std::string optError = splash::playerOptions(editor::loadPlayerSettings(root), root, title, opt);
            // Without an icon of its own the Windows launcher wears the memory
            // card icon's first frame, as the console draws it.
            if (!opt.icon.size) {
                const editor::MemCardIcon icon = editor::memCardIcon(scene.settings.memCard.icons, root);
                if (!icon.frames.empty() && icon.frames[0].error.empty()) opt.icon = {16, icon.frames[0].rgba};
            }
            splash::PlayerResult r;
            if (optError.empty())
                r = splash::writePlayer(bin, redux, out, title, stub, opt);
            else
                r.error = optError;
            for (std::string& w : r.warnings) x.disc.exported.warnings.push_back(std::move(w));
            if (!r.error.empty()) x.disc.exported.errors.push_back(std::move(r.error));
            x.launcher = r.launcher;
        }
        std::filesystem::remove_all(scratch, ec);
        return x;
    });
}

void startPlayerExport(State& st, const editor::Document& doc, bool web, bool link) {
    State::Play& p = st.play;
    if (p.player.valid() || doc.projectRoot().empty()) return;
    if (const std::string off = link ? std::string() : web ? webExportOff(st) : playerExportOff(st); !off.empty()) {
        notify(st, off, true);
        return;
    }
    if (!editor::missingDiscTools(editor::withDefaults(p.tools, p.bundleDir)).empty()) {
        p.openSetup = true;
        p.setupFor = 1;
        return;
    }
    if (const std::filesystem::path& to = link ? p.webLinkTo : web ? p.webTo : p.playerTo; !to.empty()) {
        buildPlayer(st, doc, to, web, link);
        return;
    }
    const std::string loc = utf8(doc.projectRoot());
    const FileAsk ask = link ? FileAsk::ExportWebLink : web ? FileAsk::ExportWeb : FileAsk::ExportPlayer;
    ui::showOpenFolderDialog(link  ? "export-web-link"
                             : web ? "export-web"
                                   : "export-player",
                             onFilePicked, reinterpret_cast<void*>(static_cast<intptr_t>(ask)), loc.c_str(), false);
}

// Reports a finished Export Standalone Player like Export, the link opening the player's folder.
void updatePlayerExport(State& st) {
    State::Play& p = st.play;
    if (!p.player.valid() || p.player.wait_for(std::chrono::seconds(0)) != std::future_status::ready) return;
    State::Play::PlayerExport x = p.player.get();
    const std::string what = p.playerLink  ? "Export Web Link"
                             : p.playerWeb ? "Export for the Web"
                                           : "Export Standalone Player";
    reportBuild(st, what.c_str(), p.playerLaunch, x.disc.exported);
    if (!x.disc.exported.ok()) {
        notify(st, editor::buildFailure(what + " failed", x.disc.exported), true);
        return;
    }
    scriptLine(nullptr, (p.playerWeb ? "web: " : "player: ") + utf8(x.launcher));
    notify(st,
           (p.playerWeb ? "Web export written: " : "Standalone player written: ") + utf8(x.launcher.filename()) +
               " in " + utf8(p.playerOut.filename()) +
               (p.playerLink  ? " (put the folder on a web host that sends Access-Control-Allow-Origin)"
                : p.playerWeb ? " (put the folder on a web host)"
                              : " (zip the folder to hand it out)"),
           false);
    st.noticeReveal = x.launcher;
    st.noticeUntil = ImGui::GetTime() + 20;
}

// Opens `file` as the document. The scene is parsed first, so a file that does
// not load leaves the open document as it was.
bool openScene(State& st, editor::Document& doc, const std::filesystem::path& file) {
    std::error_code ec;
    std::filesystem::path abs = std::filesystem::absolute(file, ec);
    if (ec) abs = file;
    const std::string name = utf8(abs.filename());
    try {
        (void)splash::loadScene(abs);
    } catch (const std::exception& e) {
        notify(st, "Could not open " + name + ": " + e.what(), true);
        st.recent.remove(abs);
        return false;
    }
    stopPlay(st.play);
    st.play.gameFocus = false;
    const std::filesystem::path root = splash::projectRootOf(abs);
    if (auto err = doc.load(root, abs.lexically_relative(root))) {
        notify(st, "Could not open " + name + ": " + *err, true);
        return false;
    }
    st.recent.add(abs);
    st.recentProjects.add(root);
    st.saveError.clear();
    notify(st, "Opened " + utf8(root.filename()) + " / " + name, false);
    return true;
}

// File > Open Project... and Recent projects: opens `dir`'s start scene
// (editor::projectStartScene). A folder that is no project (no .scene in it)
// is refused and leaves Recent projects. Scripted runs print "openproject:
// opened <folder> <scene>" or "openproject: failed <reason>".
static bool openProject(State& st, editor::Document& doc, const std::filesystem::path& folder) {
    std::error_code ec;
    std::filesystem::path dir = std::filesystem::absolute(folder, ec);
    if (ec) dir = folder;
    if (!dir.has_filename()) dir = dir.parent_path();  // a trailing separator
    const std::filesystem::path scene = editor::projectStartScene(dir);
    if (scene.empty()) {
        const std::string why = utf8(dir.filename()) + " is not a project: it holds no .scene file";
        scriptLine(nullptr, "openproject: failed " + why);
        notify(st, "Could not open " + why + ". Use File > New Project... to make one.", true);
        st.recentProjects.remove(dir);
        return false;
    }
    if (!openScene(st, doc, dir / scene)) {
        scriptLine(nullptr, "openproject: failed could not open " + utf8(scene));
        return false;
    }
    scriptLine(nullptr, "openproject: opened " + utf8(dir.filename()) + " " + utf8(scene));
    return true;
}

bool saveDoc(State& st, editor::Document& doc) {
    auto err = doc.save();
    st.saveError = err ? "Save failed: " + *err : std::string();
    if (err) {
        std::fprintf(stderr, "save failed: %s\n", err->c_str());
        return false;
    }
    if (!doc.inPrefabMode()) st.recent.add(doc.scenePath());
    return true;
}

void saveDocAs(editor::Document& doc) {
    const std::string loc = utf8(doc.projectRoot() / doc.scenePath().filename());
    ui::showSaveFileDialog("save-as", onFilePicked, reinterpret_cast<void*>(static_cast<intptr_t>(FileAsk::SaveAs)),
                           kSceneFilter, 1, doc.projectRoot().empty() ? nullptr : loc.c_str());
}

static void perform(State& st, editor::Document& doc, State::Pending what, const std::filesystem::path& path) {
    switch (what) {
        case State::Pending::New: {
            // The New Project modal: templates listed afresh, the name cleared,
            // the location kept from last time (Documents the first time).
            State::NewProjectDialog& np = st.newProject;
            np.templates = editor::listTemplates(np.templatesDir);
            np.selected = 0;
            np.name.clear();
            np.error.clear();
            if (np.location.empty()) {
                const char* docs = SDL_GetUserFolder(SDL_FOLDER_DOCUMENTS);
                if (!docs) docs = SDL_GetUserFolder(SDL_FOLDER_HOME);
                if (docs) np.location = docs;
                while (np.location.size() > 1 && (np.location.back() == '/' || np.location.back() == '\\'))
                    np.location.pop_back();
            }
            np.open = true;
            break;
        }
        case State::Pending::Open: {
            const std::string loc = utf8(doc.projectRoot());
            ui::showOpenFileDialog("open", onFilePicked, reinterpret_cast<void*>(static_cast<intptr_t>(FileAsk::Open)),
                                   kOpenFilter, 1, loc.empty() ? nullptr : loc.c_str(), false);
            break;
        }
        case State::Pending::Recent:
            openScene(st, doc, path);
            break;
        case State::Pending::NewScene:
            st.newScene.name.clear();
            st.newScene.error.clear();
            st.newScene.open = true;
            break;
        case State::Pending::OpenProject: {
            // The folder that holds the open project, so a sibling is a click away.
            const std::string loc = utf8(doc.projectRoot().parent_path());
            ui::showOpenFolderDialog("open-project", onFilePicked,
                                     reinterpret_cast<void*>(static_cast<intptr_t>(FileAsk::OpenProject)),
                                     doc.projectRoot().empty() ? nullptr : loc.c_str(), false);
            break;
        }
        case State::Pending::RecentProject:
            openProject(st, doc, path);
            break;
        case State::Pending::Quit:
            st.quit = true;
            break;
        case State::Pending::ImportUnity:
            // The folders are kept from last time; the report page is gone.
            st.unityImport.result.reset();
            st.unityImport.error.clear();
            st.unityImport.open = true;
            break;
        case State::Pending::None:
            break;
    }
}

// Runs `what` now, or after the unsaved-changes prompt when there are changes.
void request(State& st, editor::Document& doc, State::Pending what, const std::filesystem::path& path) {
    // Another scene, a new project or quitting: out of prefab mode first (the prefab saved), so the prompt below is the
    // scene's.
    if (!leavePrefabMode(st, doc)) return;
    if (!doc.dirty() && !st.scripts.dirtyCount()) {
        perform(st, doc, what, path);
        return;
    }
    st.pending = what;
    st.pendingPath = path;
    st.openUnsaved = true;
}

bool openDropped(State& st, editor::Document& doc, const std::filesystem::path& file) {
    if (file.extension() == splash::kProjectExtension)
        request(st, doc, State::Pending::RecentProject, file.parent_path());
    else if (file.extension() == ".scene")
        request(st, doc, State::Pending::Recent, file);
    else
        return false;
    return true;
}

// Answers from the file dialogs, applied on the UI thread.
void filesPending(State& st, editor::Document& doc) {
    FileAsk ask;
    std::string picked;
    {
        std::lock_guard<std::mutex> lock(g_fileMutex);
        ask = g_fileAsk;
        picked = std::move(g_filePath);
        g_fileAsk = FileAsk::None;
    }
    if (ask == FileAsk::None) return;
    const std::filesystem::path path = fromUtf8(picked);
    if (ask == FileAsk::Open && path.extension() == splash::kProjectExtension) {
        openProject(st, doc, path.parent_path());
    } else if (ask == FileAsk::Open) {
        openScene(st, doc, path);
    } else if (ask == FileAsk::OpenProject) {
        openProject(st, doc, path);
    } else if (ask == FileAsk::ExportDisc) {
        buildDisc(st, doc, path);
    } else if (ask == FileAsk::ExportPlayer || ask == FileAsk::ExportWeb || ask == FileAsk::ExportWebLink) {
        buildPlayer(st, doc, path, ask == FileAsk::ExportWeb, ask == FileAsk::ExportWebLink);
    } else if (ask == FileAsk::SaveAs) {
        std::optional<std::filesystem::path> rel = editor::sceneInProject(doc.projectRoot(), path);
        if (!rel) {
            notify(st,
                   "Save the scene inside the project folder " + utf8(doc.projectRoot().filename()) +
                       ": its models, textures and scripts are found relative to it",
                   true);
            return;
        }
        if (auto err = doc.saveAs(*rel)) {
            st.saveError = "Save failed: " + *err;
            return;
        }
        st.saveError.clear();
        st.recent.add(doc.scenePath());
        notify(st, "Saved as " + utf8(*rel), false);
    }
}

// "Save changes to X?" before New, Open, a recent scene or quitting.
void unsavedPrompt(State& st, editor::Document& doc, ImVec2 size) {
    const char* id = "##unsaved";
    if (st.openUnsaved) {
        st.openUnsaved = false;
        ImGui::OpenPopup(id);
        // Asked from a minimized or background window (closed from the
        // taskbar): bring it up, and flash it in case the system refuses
        // to let it take focus.
        if (SDL_Window* win = SDL_GL_GetCurrentWindow()) {
            const SDL_WindowFlags flags = SDL_GetWindowFlags(win);
            if (flags & SDL_WINDOW_MINIMIZED) SDL_RestoreWindow(win);
            if (!(flags & SDL_WINDOW_INPUT_FOCUS)) {
                SDL_RaiseWindow(win);
                SDL_FlashWindow(win, SDL_FLASH_UNTIL_FOCUSED);
            }
        }
    }
    const float w = 440;
    const bool open = beginModal(id, size, w, 0.42f);
    st.unsavedShown = open;
    if (!open) return;
    Fonts& f = fonts();
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const ImVec2 o = ImGui::GetCursorScreenPos();
    const float inner = w - space::lg * 2;
    float y = o.y;
    // Changed scripts are asked about with the scene.
    const int scripts = st.scripts.dirtyCount();
    const std::string what =
        scripts == 0 ? doc.sceneStem()
        : !doc.dirty()
            ? (scripts == 1 ? std::string("1 script") : std::to_string(scripts) + " scripts")
            : doc.sceneStem() + (scripts == 1 ? " and 1 script" : " and " + std::to_string(scripts) + " scripts");
    const std::string title = "Save changes to " + what + "?";
    text(dl, ImVec2(o.x, y), f.semibold, type::title, color::text, title.c_str());
    y += 26;
    text(dl, ImVec2(o.x, y), f.regular, type::label, color::textDim, "Your changes are lost if you don't save them.");
    y += 34;
    const float sw = buttonWidth(nullptr, "Save"), dw = buttonWidth(nullptr, "Don't save"),
                cw = buttonWidth(nullptr, "Cancel");
    float bx = o.x + inner - sw;
    State::Pending go = State::Pending::None;
    bool close = false;
    if (button("save", ImVec2(bx, y), nullptr, "Save", ButtonKind::Primary) ||
        ImGui::IsKeyPressed(ImGuiKey_Enter, false)) {
        std::string err;
        bool saved = (!doc.dirty() || saveDoc(st, doc)) && st.scripts.saveAll(&err);
        if (!err.empty()) notify(st, "Save failed: " + err, true);
        if (saved) go = st.pending;
        close = true;
    }
    bx -= space::sm + dw;
    if (button("discard", ImVec2(bx, y), nullptr, "Don't save", ButtonKind::Secondary)) {
        go = st.pending;
        close = true;
    }
    if (button("cancel", ImVec2(o.x, y), nullptr, "Cancel", ButtonKind::Ghost) ||
        ImGui::IsKeyPressed(ImGuiKey_Escape, false))
        close = true;
    (void)cw;
    y += size::field + 6;
    ImGui::SetCursorScreenPos(o);
    ImGui::Dummy(ImVec2(inner, y - o.y));
    if (close) {
        ImGui::CloseCurrentPopup();
        st.unsavedShown = false;
        const std::filesystem::path path = st.pendingPath;
        st.pending = State::Pending::None;
        st.pendingPath.clear();
        if (go != State::Pending::None) perform(st, doc, go, path);
    }
    ImGui::EndPopup();
}

}  // namespace mainscreen
