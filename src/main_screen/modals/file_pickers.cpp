#include "main_screen/main_screen_internal.h"

namespace mainscreen {

static bool isBlocksPath(const std::string& p) { return p.size() >= 7 && p.compare(p.size() - 7, 7, ".blocks") == 0; }

static std::optional<std::string> readTextFile(const std::filesystem::path& p) {
    std::ifstream in(p, std::ios::binary);
    if (!in) return std::nullopt;
    return std::string(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
}

// Whether the script at `lua` (a project path) defines onInteract: its tab's
// text when it is open in one, else the file. Worked out again when the tab's
// text changes, or for a file at most once a second and when its time does.
bool interactDefined(State& st, const editor::Document& doc, const std::string& lua, bool* exists) {
    State::InteractEvent& c = st.interactEvent;
    const std::filesystem::path abs = doc.resolve(lua);
    const bool blocks = isBlocksPath(lua);
    if (std::optional<uint64_t> rev = st.scripts.tabRevision(abs)) {
        if (c.file != lua || c.tabRevision != rev) {
            c.file = lua;
            c.tabRevision = rev;
            c.exists = true;
            c.checkedAt = -1;
            c.defined =
                editor::scriptDefinesCallback(st.scripts.tabText(abs).value_or(std::string()), blocks, "onInteract");
        }
        *exists = c.exists;
        return c.defined;
    }
    const double now = ImGui::GetTime();
    if (c.file == lua && !c.tabRevision && c.checkedAt >= 0 && now - c.checkedAt < 1.0) {
        *exists = c.exists;
        return c.defined;
    }
    std::error_code ec;
    const std::filesystem::file_time_type mtime = std::filesystem::last_write_time(abs, ec);
    const bool there = !ec;
    if (c.file != lua || c.tabRevision || c.checkedAt < 0 || there != c.exists || (there && mtime != c.mtime)) {
        std::optional<std::string> text = there ? readTextFile(abs) : std::nullopt;
        c.file = lua;
        c.tabRevision.reset();
        c.mtime = there ? mtime : std::filesystem::file_time_type{};
        c.exists = there && text.has_value();
        c.defined = text && editor::scriptDefinesCallback(*text, blocks, "onInteract");
    }
    c.checkedAt = now;
    *exists = c.exists;
    return c.defined;
}

// The Interactable section's Add onInteract: an empty onInteract(self) added
// to the object's script file (a block script gets an "when interacted with"
// stack under its others), and to its tab's unsaved text when it has some;
// then the script opens.
void addInteractEvent(State& st, editor::Document& doc, const std::string& lua) {
    const std::filesystem::path abs = doc.resolve(lua);
    const bool blocks = isBlocksPath(lua);
    std::optional<std::string> text = readTextFile(abs);
    if (!text) {
        notify(st, "Cannot read " + lua, true);
        return;
    }
    if (!editor::scriptDefinesCallback(*text, blocks, "onInteract")) {
        const std::string out = editor::addInteractCallback(*text, blocks);
        if (out.empty()) {
            notify(st, "Cannot add onInteract: " + fileName(lua) + " is not a block script that loads", true);
            return;
        }
        std::ofstream o(abs, std::ios::binary | std::ios::trunc);
        o << out;
        if (!o.flush()) {
            notify(st, "Cannot write " + lua, true);
            return;
        }
    }
    auto add = [blocks](const std::string& t) {
        if (editor::scriptDefinesCallback(t, blocks, "onInteract")) return t;
        const std::string out = editor::addInteractCallback(t, blocks);
        return out.empty() ? t : out;
    };
    if (blocks)
        st.scripts.rewriteUnsavedBlocks({abs}, add);
    else
        st.scripts.rewriteUnsaved({abs}, add);
    st.scripts.reloadFromDisk();
    doc.refreshAssets({lua});
    st.interactEvent.checkedAt = -1;
    st.interactEvent.file.clear();
    openScript(st, doc, lua);
}

// ---- File menu: projects, scenes, and the unsaved-changes prompt ----

float centerY(ImFont* font, float size, float y0, float y1) {
    return std::floor(y0 + (y1 - y0 - measure(font, size, "Ag").y) * 0.5f);
}

std::mutex g_fileMutex;

FileAsk g_fileAsk = FileAsk::None;

std::string g_filePath;

void SDLCALL onFilePicked(void* kind, const char* const* files, int) {
    if (!files || !files[0]) return;
    std::lock_guard<std::mutex> lock(g_fileMutex);
    g_fileAsk = static_cast<FileAsk>(reinterpret_cast<intptr_t>(kind));
    g_filePath = files[0];
}

const SDL_DialogFileFilter kSceneFilter[] = {{"psxsplash scene", "scene"}};
const SDL_DialogFileFilter kOpenFilter[] = {{"psxsplash scene or project", "scene;psxsplashproj"}};

// The folder New Project's Choose folder... picked, for its Location field.
std::mutex g_newProjMutex;

std::optional<std::string> g_newProjPicked;

void SDLCALL onNewProjectFolder(void*, const char* const* files, int) {
    if (!files || !files[0]) return;
    std::lock_guard<std::mutex> lock(g_newProjMutex);
    g_newProjPicked = files[0];
}

const SDL_DialogFileFilter kDiscFilter[] = {{"Disc image", "bin"}};

// The licence file the Disc section's Choose file... picked, until it is saved.
std::mutex g_licenceMutex;

std::optional<std::string> g_licencePicked;

void SDLCALL onLicencePicked(void*, const char* const* files, int) {
    if (!files || !files[0]) return;
    std::lock_guard<std::mutex> lock(g_licenceMutex);
    g_licencePicked = files[0];
}

const SDL_DialogFileFilter kLicenceFilter[] = {{"Disc licence", "dat"}, {"All files", "*"}};

// A file the Standalone player section's pickers chose (userdata 0: the icon,
// 1: the pcsx.json), until the frame saves it.
std::mutex g_playerPickMutex;

std::optional<std::pair<int, std::string>> g_playerPicked;

void SDLCALL onPlayerFilePicked(void* which, const char* const* files, int) {
    if (!files || !files[0]) return;
    std::lock_guard<std::mutex> lock(g_playerPickMutex);
    g_playerPicked = std::make_pair(int(reinterpret_cast<intptr_t>(which)), std::string(files[0]));
}

const SDL_DialogFileFilter kPlayerIconFilter[] = {{"Image", "png;jpg;jpeg;bmp;tga"}};

const SDL_DialogFileFilter kPlayerConfigFilter[] = {{"pcsx-redux settings", "json"}, {"All files", "*"}};

// The logo the licence builder's Choose file... picked, until the frame reads it.
std::mutex g_licenceTmdMutex;

std::optional<std::string> g_licenceTmdPicked;

void SDLCALL onLicenceTmdPicked(void*, const char* const* files, int) {
    if (!files || !files[0]) return;
    std::lock_guard<std::mutex> lock(g_licenceTmdMutex);
    g_licenceTmdPicked = files[0];
}

const SDL_DialogFileFilter kTmdFilter[] = {{"TMD logo or model", "tmd;gltf;glb;fbx;obj;blend"}, {"All files", "*"}};

std::mutex g_trackMutex;

std::optional<std::string> g_trackPicked;

void SDLCALL onTrackPicked(void*, const char* const* files, int) {
    if (!files || !files[0]) return;
    std::lock_guard<std::mutex> lock(g_trackMutex);
    g_trackPicked = files[0];
}

const SDL_DialogFileFilter kAudioFilter[] = {{"Audio (WAV, AIFF, MP3, Ogg, FLAC)", splash::kAudioExtensions},
                                             {"All files", "*"}};

std::mutex g_songMutex;

std::optional<std::string> g_songPicked;

void SDLCALL onSongPicked(void*, const char* const* files, int) {
    if (!files || !files[0]) return;
    std::lock_guard<std::mutex> lock(g_songMutex);
    g_songPicked = files[0];
}

const SDL_DialogFileFilter kSongFilter[] = {{"Songs (XM, MOD)", "xm;mod"}, {"All files", "*"}};

std::mutex g_movieMutex;

std::optional<std::string> g_moviePicked;

void SDLCALL onMoviePicked(void*, const char* const* files, int) {
    if (!files || !files[0]) return;
    std::lock_guard<std::mutex> lock(g_movieMutex);
    g_moviePicked = files[0];
}

const SDL_DialogFileFilter kMovieFilter[] = {{"Movies and subtitles (STR, SBS, SRT)", "str;sbs;srt"},
                                             {"All files", "*"}};

// A typed volume name character: upper-cased, dropped unless the volume name
// keeps it (splash::volumeName's rule).
int volumeChar(ImGuiInputTextCallbackData* d) {
    if (d->EventChar >= 0x80) return 1;
    const std::string kept = splash::volumeName(std::string(1, char(d->EventChar)));
    if (kept.empty()) return 1;
    d->EventChar = ImWchar(static_cast<unsigned char>(kept[0]));
    return 0;
}

}  // namespace mainscreen
