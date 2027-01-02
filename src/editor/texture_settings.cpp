#include "editor/texture_settings.hh"

#include <filesystem>
#include <map>
#include <memory>
#include <system_error>

#include "editor/document.hh"
#include "editor/file_swaps.hh"

namespace editor {

namespace fs = std::filesystem;

const TextureSettingsState& textureSettings(const Document& doc, const std::string& texPath) {
    static std::map<fs::path, TextureSettingsState> seen;
    static const Document* seenDoc = nullptr;
    static unsigned seenRevision = 0, seenLoad = 0;
    if (seenDoc != &doc || seenRevision != doc.revision() || seenLoad != doc.loadId()) {
        seen.clear();
        seenDoc = &doc;
        seenRevision = doc.revision();
        seenLoad = doc.loadId();
    }
    const fs::path image = doc.resolve(texPath);
    const auto [it, fresh] = seen.try_emplace(image);
    TextureSettingsState& st = it->second;
    if (!fresh) return st;
    const fs::path file = splash::textureSettingsPath(image);
    st.exists = readBytes(file, &st.text);
    if (!st.exists) return st;
    try {
        st.settings = splash::parseTextureSettings(st.text, file);
    } catch (const std::exception& ex) {
        st.error = ex.what();
    }
    return st;
}

bool setTextureKey(Document& doc, const std::string& texPath, const std::optional<splash::TextureKey>& key,
                   std::string* error) {
    FileSwapsCommand::File f;
    f.path = splash::textureSettingsPath(doc.resolve(texPath));
    if (std::string bytes; readBytes(f.path, &bytes)) f.before = bytes;
    if (key) {
        splash::TextureSettings s;
        s.transparent = key;
        f.after = splash::textureSettingsJson(s);
    }
    if (f.before == f.after) return true;
    std::error_code ec;
    if (f.after ? !writeBytes(f.path, *f.after) : !fs::remove(f.path, ec)) {
        if (error) *error = "could not write " + f.path.string();
        return false;
    }
    auto cmd = std::make_unique<FileSwapsCommand>();
    cmd->files.push_back(std::move(f));
    cmd->recheck = {texPath};
    doc.execute(std::move(cmd));
    return true;
}

}  // namespace editor
