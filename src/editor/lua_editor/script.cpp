#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <initializer_list>
#include <iterator>
#include <map>
#include <regex>
#include <set>
#include <stdexcept>
#include <system_error>
#include <unordered_map>

#include "editor/lua_editor.hh"
#include "editor/lua_editor/internal.hh"
#include "luacompile.hh"

namespace editor::lua {

using namespace detail;

// --- Script -----------------------------------------------------------------

Script::Stamp Script::stamp() const {
    Stamp s;
    std::error_code ec;
    s.time = std::filesystem::last_write_time(m_path, ec);
    if (ec) return Stamp();
    s.size = std::filesystem::file_size(m_path, ec);
    s.exists = !ec;
    return s;
}

bool Script::read(std::string* text, std::string* error) const {
    std::ifstream in(m_path, std::ios::binary);
    if (!in) {
        if (error) *error = "cannot read " + m_path.filename().string();
        return false;
    }
    text->assign(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
    return true;
}

// The buffer's text for a file's: no byte order mark, no carriage returns.
static std::string bufferText(std::string text, bool* crlf) {
    if (text.compare(0, 3, "\xEF\xBB\xBF") == 0) text.erase(0, 3);
    *crlf = text.find("\r\n") != std::string::npos;
    text.erase(std::remove(text.begin(), text.end(), '\r'), text.end());
    return text;
}

bool Script::open(const std::filesystem::path& file, std::string* error) {
    m_path = file;
    std::error_code ec;
    std::string text;
    m_diskText.clear();
    m_stamp = Stamp();
    if (std::filesystem::exists(file, ec)) {
        m_stamp = stamp();
        if (!read(&m_diskText, error)) return false;
        text = bufferText(m_diskText, &m_crlf);
    }
    buffer.setText(text);
    m_savedRevision = std::filesystem::exists(file, ec) ? buffer.revision() : 0;
    m_checkedRevision = m_tokenRevision = 0;
    return true;
}

bool Script::changedOnDisk() {
    const Stamp now = stamp();
    if (!now.exists || now == m_stamp) return false;
    std::string text;
    if (!read(&text, nullptr)) return false;
    if (text == m_diskText) {
        m_stamp = now;  // touched, or written back the same
        return false;
    }
    return true;
}

bool Script::deletedOnDisk() const {
    if (!m_stamp.exists) return false;
    std::error_code ec;
    return !std::filesystem::exists(m_path, ec) && !ec;
}

void Script::keepMine() {
    const Stamp now = stamp();
    std::string text;
    if (now.exists && read(&text, nullptr)) {
        m_stamp = now;
        m_diskText = std::move(text);
    }
}

bool Script::reload(std::string* error) {
    const Stamp now = stamp();
    std::string raw;
    if (!read(&raw, error)) return false;
    bool crlf = false;
    const std::string text = bufferText(raw, &crlf);
    const std::string old = buffer.text();
    if (text != old) {
        // Only the part that differs is replaced, so the cursor can stay put.
        size_t pre = 0, suf = 0;
        const size_t n = std::min(old.size(), text.size());
        while (pre < n && old[pre] == text[pre]) ++pre;
        while (suf < n - pre && old[old.size() - 1 - suf] == text[text.size() - 1 - suf]) ++suf;
        while (pre > 0 && isCont(old[pre])) --pre;
        while (suf > 0 && isCont(old[old.size() - suf])) --suf;
        auto posOf = [&](size_t off) {
            Pos p;
            for (size_t i = 0; i < off; ++i) {
                if (old[i] == '\n')
                    ++p.line, p.col = 0;
                else
                    ++p.col;
            }
            return p;
        };
        auto offOf = [&](Pos p) {
            size_t off = 0;
            for (int l = 0; l < p.line; ++l) off += buffer.line(l).size() + 1;
            return off + p.col;
        };
        size_t cur = offOf(buffer.cursor());
        const long delta = (long)text.size() - (long)old.size();
        if (cur >= old.size() - suf)
            cur += delta;
        else if (cur > pre)
            cur = std::min(cur, text.size() - suf);
        buffer.replace(posOf(pre), posOf(old.size() - suf),
                       std::string_view(text).substr(pre, text.size() - suf - pre));
        Pos at;
        for (size_t i = 0; i < cur && i < text.size(); ++i) {
            if (text[i] == '\n')
                ++at.line, at.col = 0;
            else
                ++at.col;
        }
        buffer.moveTo(buffer.clamp(at));
    }
    m_crlf = crlf;
    m_stamp = now;
    m_diskText = std::move(raw);
    m_savedRevision = buffer.revision();
    return true;
}

bool Script::save(std::string* error) {
    std::error_code ec;
    if (m_path.has_parent_path()) std::filesystem::create_directories(m_path.parent_path(), ec);
    std::string text = buffer.text();
    if (m_crlf) {
        std::string crlf;
        for (char c : text) {
            if (c == '\n') crlf += '\r';
            crlf += c;
        }
        text = std::move(crlf);
    }
    // Write beside and rename, so a failed write leaves the old file.
    std::filesystem::path tmp = m_path;
    tmp += ".tmp";
    {
        std::ofstream out(tmp, std::ios::binary | std::ios::trunc);
        out.write(text.data(), (std::streamsize)text.size());
        if (!out) {
            if (error) *error = "cannot write " + m_path.filename().string();
            return false;
        }
    }
    std::filesystem::rename(tmp, m_path, ec);
    if (ec) {
        std::filesystem::remove(tmp, ec);
        if (error) *error = "cannot write " + m_path.filename().string();
        return false;
    }
    m_savedRevision = buffer.revision();
    m_diskText = std::move(text);
    m_stamp = stamp();
    return true;
}

std::string Script::title() const {
    std::u8string u = m_path.filename().u8string();
    return std::string(u.begin(), u.end());
}

const Diagnostic& Script::diagnose() {
    if (m_checkedRevision != buffer.revision()) {
        m_diag = check(buffer.text());
        m_checkedRevision = buffer.revision();
    }
    return m_diag;
}

const std::vector<std::vector<Token>>& Script::tokens() {
    if (m_tokenRevision != buffer.revision()) {
        m_tokens = tokenize(buffer.lines());
        m_tokenRevision = buffer.revision();
    }
    return m_tokens;
}

}  // namespace editor::lua
