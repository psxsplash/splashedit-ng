#include <algorithm>
#include <atomic>
#include <cctype>
#include <chrono>
#include <cmath>
#include <cstring>
#include <exception>
#include <fstream>
#include <iterator>
#include <mutex>
#include <nlohmann/json.hpp>
#include <set>
#include <system_error>

#include "blocks.hh"
#include "editor/catalog.hh"
#include "editor/project.hh"
#include "editor/project/internal.hh"
#include "editor/skin_clips.hh"
#include "scene.hh"

namespace fs = std::filesystem;

namespace editor {

using namespace project_detail;

namespace project_detail {

bool sameBytes(const fs::path& a, const fs::path& b) {
    std::error_code ec;
    if (fs::file_size(a, ec) != fs::file_size(b, ec) || ec) return false;
    std::ifstream fa(a, std::ios::binary), fb(b, std::ios::binary);
    if (!fa || !fb) return false;
    return std::equal(std::istreambuf_iterator<char>(fa), {}, std::istreambuf_iterator<char>(fb), {});
}
std::string genericUtf8(const fs::path& p) {
    std::u8string u = p.generic_u8string();
    return std::string(u.begin(), u.end());
}

// adoptAsset, or with `dryRun` where it would put the file, `copied` telling
// whether it would copy it, without changing anything.
AdoptedAsset adopt(const fs::path& project, const fs::path& file, const std::string& folder, bool dryRun) {
    AdoptedAsset r;
    std::error_code ec;
    if (project.empty() || file.empty()) {
        r.error = "no project is open";
        return r;
    }
    if (!fs::is_regular_file(file, ec)) {
        r.error = utf8(file) + " is not a file";
        return r;
    }
    fs::path root = fs::weakly_canonical(project, ec);
    fs::path src = fs::weakly_canonical(file, ec);
    if (ec) {
        r.error = ec.message();
        return r;
    }
    fs::path rel = src.lexically_relative(root);
    if (!rel.empty() && rel != "." && *rel.begin() != "..") {
        r.path = genericUtf8(rel);
        return r;
    }
    fs::path dir = root / fromUtf8(folder);
    if (!dryRun) fs::create_directories(dir, ec);
    if (ec) {
        r.error = "could not create " + utf8(dir) + ": " + ec.message();
        return r;
    }
    const std::string stem = utf8(src.stem()), ext = utf8(src.extension());
    fs::path dest = dir / src.filename();
    for (int n = 2; fs::exists(dest, ec) && !sameBytes(src, dest); ++n)
        dest = dir / fromUtf8(stem + "_" + std::to_string(n) + ext);
    if (!fs::exists(dest, ec)) {
        if (!dryRun) fs::copy_file(src, dest, ec);
        if (ec) {
            r.error = "could not copy " + utf8(src.filename()) + ": " + ec.message();
            return r;
        }
        r.copied = true;
    }
    r.path = genericUtf8(dest.lexically_relative(root));
    return r;
}

}  // namespace project_detail

AdoptedAsset adoptAsset(const fs::path& project, const fs::path& file, const std::string& folder) {
    return adopt(project, file, folder, false);
}

std::string scriptFileStem(const std::string& name) {
    std::string out;
    bool gap = false;
    for (unsigned char c : name) {
        if ((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || (c >= 'A' && c <= 'Z')) {
            if (gap && !out.empty()) out += '_';
            gap = false;
            out += char(c >= 'A' && c <= 'Z' ? c - 'A' + 'a' : c);
        } else {
            gap = true;
        }
    }
    return out.empty() ? "script" : out;
}

static const char kInteractStub[] =
    "\n"
    "-- The player pressed the interact button near this object.\n"
    "function onInteract(self)\n"
    "end\n";

std::string scriptTemplate(const std::string& name, ScriptKind kind) {
    std::string title;
    for (char c : name) title += c == '\n' || c == '\r' ? ' ' : c;
    if (kind == ScriptKind::Trigger)
        return "-- " + title +
               ": the trigger's script.\n"
               "\n"
               "-- The player walked into the box. index is the trigger's number.\n"
               "function onTriggerEnter(index)\n"
               "end\n"
               "\n"
               "-- The player left it.\n"
               "function onTriggerExit(index)\n"
               "end\n";
    if (kind == ScriptKind::Scene)
        return "-- " + title +
               ": the scene's script.\n"
               "\n"
               "-- Before the scene's objects are created.\n"
               "function onSceneCreationStart()\n"
               "end\n"
               "\n"
               "-- After every object is created and its onCreate has run.\n"
               "function onSceneCreationEnd()\n"
               "end\n";
    std::string text = "-- " + title +
                       "\n"
                       "\n"
                       "-- Once, after the scene has loaded. self is this object.\n"
                       "function onCreate(self)\n"
                       "end\n"
                       "\n"
                       "-- Every frame; dt is 4096 for one 30 fps frame. Leave it out unless needed.\n"
                       "-- function onUpdate(self, dt)\n"
                       "-- end\n";
    if (kind == ScriptKind::Interactable) text += kInteractStub;
    return text;
}

std::string blocksTemplate(ScriptKind kind) {
    splash::BlockScript s;
    auto hat = [&](const char* op, float y) { s.stacks.push_back({40, y, {splash::Block{op, {}, {}, {}}}}); };
    if (kind == ScriptKind::Trigger) {
        hat("on_trigger_enter", 40);
        hat("on_trigger_exit", 160);
    } else {
        hat(kind == ScriptKind::Scene ? "on_scene_start" : "on_create", 40);
        if (kind == ScriptKind::Interactable) hat("on_interact", 160);
    }
    return splash::saveBlocks(s);
}

NewScript writeNewScript(const fs::path& project, const std::string& folder, const std::string& stem,
                         ScriptLanguage lang, const std::string& text) {
    NewScript r;
    std::error_code ec;
    if (project.empty()) {
        r.error = "no project is open";
        return r;
    }
    const fs::path dir = folder.empty() ? project : project / fromUtf8(folder);
    fs::create_directories(dir, ec);
    if (ec) {
        r.error = "could not create " + utf8(dir) + ": " + ec.message();
        return r;
    }
    // A stem is taken when either language has a file of it.
    auto taken = [&](const std::string& st) {
        return fs::exists(dir / fromUtf8(st + ".lua"), ec) || fs::exists(dir / fromUtf8(st + ".blocks"), ec);
    };
    std::string name = stem;
    for (int n = 2; taken(name); ++n) name = stem + "_" + std::to_string(n);
    const fs::path dest = dir / fromUtf8(name + (lang == ScriptLanguage::Blocks ? ".blocks" : ".lua"));
    std::ofstream out(dest, std::ios::binary);
    out << text;
    if (!out.flush()) {
        r.error = "could not write " + utf8(dest);
        return r;
    }
    r.path = (folder.empty() ? "" : folder + "/") + utf8(dest.filename());
    return r;
}

bool scriptDefinesCallback(const std::string& text, bool blocks, std::string_view callback) {
    if (callback.empty()) return false;
    if (blocks) {
        try {
            splash::BlockScript b = splash::parseBlocks(text, "script");
            for (const splash::BlockStack& st : b.stacks)
                if (!st.blocks.empty() && splash::hatCallback(st.blocks[0].op) == callback) return true;
        } catch (const std::exception&) {
        }
        return false;
    }
    // Walk the lines, skipping --[[ ]] (or --[==[ ]==]) block comments.
    std::string closer;  // "]]" style closer while inside a block comment
    size_t pos = 0;
    while (pos <= text.size()) {
        size_t eol = text.find('\n', pos);
        if (eol == std::string::npos) eol = text.size();
        std::string_view line(text.data() + pos, eol - pos);
        if (!closer.empty()) {
            size_t e = line.find(closer);
            if (e == std::string_view::npos) {
                pos = eol + 1;
                continue;
            }
            line.remove_prefix(e + closer.size());
            closer.clear();
        }
        size_t i = 0;
        while (i < line.size() && (line[i] == ' ' || line[i] == '\t' || line[i] == '\r')) i++;
        std::string_view rest = line.substr(i);
        if (rest.starts_with("--[")) {
            size_t j = 3, eq = 0;
            while (j < rest.size() && rest[j] == '=') j++, eq++;
            if (j < rest.size() && rest[j] == '[') {
                std::string close = "]" + std::string(eq, '=') + "]";
                if (rest.find(close, j + 1) == std::string_view::npos) closer = close;
            }
        } else if (rest.starts_with("function")) {
            rest.remove_prefix(8);
            if (!rest.empty() && (rest[0] == ' ' || rest[0] == '\t')) {
                while (!rest.empty() && (rest[0] == ' ' || rest[0] == '\t')) rest.remove_prefix(1);
                if (rest.starts_with(callback)) {
                    rest.remove_prefix(callback.size());
                    while (!rest.empty() && (rest[0] == ' ' || rest[0] == '\t')) rest.remove_prefix(1);
                    if (rest.empty() || rest[0] == '(' || rest[0] == '\r') return true;
                }
            }
        }
        pos = eol + 1;
    }
    return false;
}

std::string addInteractCallback(const std::string& text, bool blocks) {
    if (blocks) {
        splash::BlockScript b;
        try {
            if (!text.empty()) b = splash::parseBlocks(text, "script");
        } catch (const std::exception&) {
            return {};
        }
        float y = 40;
        // Below every stack: about 60 px a block (C block bodies included).
        auto count = [](auto&& self, const std::vector<splash::Block>& bs) -> int {
            int n = 0;
            for (const splash::Block& bl : bs) {
                n++;
                for (const auto& body : bl.bodies) n += self(self, body);
            }
            return n;
        };
        for (const splash::BlockStack& st : b.stacks)
            y = std::max(y, st.y + 60.0f * float(count(count, st.blocks)) + 60.0f);
        b.stacks.push_back({40, y, {splash::Block{"on_interact", {}, {}, {}}}});
        return splash::saveBlocks(b);
    }
    std::string out = text;
    if (!out.empty() && out.back() != '\n') out += '\n';
    out += out.empty() ? std::string(kInteractStub + 1) : std::string(kInteractStub);
    return out;
}

NewScript createScript(const fs::path& project, const std::string& name, ScriptKind kind, ScriptLanguage lang) {
    const std::string stem = scriptFileStem(kind == ScriptKind::Trigger ? name + " trigger" : name);
    return writeNewScript(project, "scripts", stem, lang,
                          lang == ScriptLanguage::Blocks ? blocksTemplate(kind) : scriptTemplate(name, kind));
}

}  // namespace editor
