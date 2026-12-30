#include "webexport.hh"

#include <algorithm>
#include <cstdio>
#include <fstream>
#include <iterator>
#include <stdexcept>
#include <system_error>

#include "player.hh"

namespace fs = std::filesystem;

namespace splash {

namespace {

std::string utf8(const fs::path& p) {
    std::u8string u = p.u8string();
    return std::string(u.begin(), u.end());
}

std::string htmlEscaped(const std::string& s) {
    std::string o;
    for (char c : s) {
        switch (c) {
            case '&':
                o += "&amp;";
                break;
            case '<':
                o += "&lt;";
                break;
            case '>':
                o += "&gt;";
                break;
            case '"':
                o += "&quot;";
                break;
            case '\'':
                o += "&#39;";
                break;
            default:
                o += c;
        }
    }
    return o;
}

// `s` as a double-quoted JavaScript string that is safe inside <script>:
// no quote, backslash, control character, < or > (</script>), U+2028 or
// U+2029 left as it is.
std::string jsString(const std::string& s) {
    std::string o = "\"";
    for (size_t i = 0; i < s.size(); ++i) {
        const unsigned char c = static_cast<unsigned char>(s[i]);
        if (c == 0xE2 && i + 2 < s.size() && static_cast<unsigned char>(s[i + 1]) == 0x80 &&
            (static_cast<unsigned char>(s[i + 2]) & 0xFE) == 0xA8) {
            o += static_cast<unsigned char>(s[i + 2]) == 0xA8 ? "\\u2028" : "\\u2029";
            i += 2;
        } else if (c == '"' || c == '\\' || c < 0x20 || c == '<' || c == '>' || c == 0x7F) {
            char b[8];
            std::snprintf(b, sizeof b, "\\u%04x", c);
            o += b;
        } else {
            o += static_cast<char>(c);
        }
    }
    return o + "\"";
}

}  // namespace

std::string webDirError(const fs::path& out) { return exportDirError(out, kWebMarker, "web export"); }

std::string webPage(const std::string& title, const std::string& cue) {
    return R"html(<!doctype html>
<html lang="en">
<head>
<meta charset="utf-8">
<script src="enable-threads.js"></script>
<title>)html" +
           htmlEscaped(title) +
           R"html(</title>
<meta name="viewport" content="width=device-width, initial-scale=1">
<style>
html, body { margin: 0; height: 100%; background: #000; overflow: hidden; }
canvas { position: fixed; inset: 0; width: 100%; height: 100%; border: 0; display: block; }
#note { position: fixed; left: 0; right: 0; top: 45%; text-align: center; color: #aaa; font: 16px sans-serif; }
</style>
</head>
<body>
<canvas id="canvas" tabindex="-1" oncontextmenu="event.preventDefault()"></canvas>
<div id="note">Loading...</div>
<script>
var cue = )html" +
           jsString(cue) +
           R"html(;
var note = document.getElementById('note');
function fail(why) { note.hidden = false; note.textContent = why; }
var Module = {
  canvas: document.getElementById('canvas'),
  arguments: ['-kiosk', '-run', '-iso', '/disc/' + cue],
  // The disc, fetched into the emulator's /disc before it starts.
  preRun: [function () {
    Module.addRunDependency('disc');
    (async function () {
      var get = async function (name) {
        var r = await fetch('game/' + encodeURIComponent(name));
        if (!r.ok) throw new Error(name + ': HTTP ' + r.status);
        return new Uint8Array(await r.arrayBuffer());
      };
      var text = await get(cue);
      Module.FS_createPath('/', 'disc', true, true);
      Module.FS_createDataFile('/disc', cue, text, true, true, true);
      for (var m of new TextDecoder().decode(text).matchAll(/FILE\s+"([^"]+)"/g))
        Module.FS_createDataFile('/disc', m[1], await get(m[1]), true, true, true);
      Module.removeRunDependency('disc');
    })().catch(function (e) { fail('Could not load the game: ' + e.message); });
  }],
  onRuntimeInitialized: function () { note.hidden = true; },
  print: function (t) { console.log(t); },
  printErr: function (t) { console.error(t); }
};
// Threads need the page cross-origin isolated: the server's headers, or
// enable-threads.js, which reloads the page once isolated.
if (self.crossOriginIsolated) {
  var s = document.createElement('script');
  s.src = 'pcsx-redux.js';
  document.body.appendChild(s);
} else if (!('serviceWorker' in navigator) || location.protocol === 'file:') {
  fail('This game needs to be opened from a web server, over https or from localhost.');
} else {
  setTimeout(function () {
    fail('This browser did not let the page isolate itself, which the emulator needs: try another browser, or a host that sends Cross-Origin-Opener-Policy and Cross-Origin-Embedder-Policy headers.');
  }, 15000);
}
</script>
</body>
</html>
)html";
}

std::string writeWeb(const fs::path& bin, const fs::path& reduxWebDir, const fs::path& out, const std::string& title) {
    std::error_code ec;
    for (const char* f : kReduxWebFiles)
        if (!fs::is_regular_file(reduxWebDir / f, ec))
            return "the pcsx-redux web build in " + utf8(reduxWebDir) + " has no " + f;
    fs::path cue = bin;
    cue.replace_extension(".cue");
    if (!fs::is_regular_file(bin, ec) || !fs::is_regular_file(cue, ec)) return "disc image not found: " + utf8(bin);
    if (std::string e = webDirError(out); !e.empty()) return e;
    if (fs::exists(out, ec) && fs::equivalent(out, reduxWebDir, ec))
        return "the web export folder " + utf8(out) + " is the pcsx-redux web build it copies: pick another folder";
    const fs::path inBin = fs::weakly_canonical(bin, ec), inOut = fs::weakly_canonical(out, ec);
    if (std::mismatch(inOut.begin(), inOut.end(), inBin.begin(), inBin.end()).first == inOut.end())
        return "the disc image " + utf8(bin) + " is inside the web export folder " + utf8(out);
    try {
        fs::create_directories(out);
        removeExported(out, kWebMarker);
        std::string marker;
        for (const char* f : kReduxWebFiles) {
            fs::copy_file(reduxWebDir / f, out / f, fs::copy_options::overwrite_existing);
            marker += std::string(f) + "\n";
        }
        fs::create_directories(out / "game");
        fs::copy_file(bin, out / "game" / bin.filename(), fs::copy_options::overwrite_existing);
        fs::copy_file(cue, out / "game" / cue.filename(), fs::copy_options::overwrite_existing);
        const auto write = [](const fs::path& file, const std::string& text) {
            std::ofstream f(file, std::ios::binary | std::ios::trunc);
            f << text;
            f.close();
            if (!f) throw std::runtime_error("cannot write " + utf8(file));
        };
        write(out / "index.html", webPage(title, utf8(cue.filename())));
        write(out / kWebMarker, marker + "game\nindex.html\n");
    } catch (const std::exception& e) {
        return e.what();
    }
    return {};
}

std::string webLinkPath(const std::string& cue) {
    std::string o = "game/";
    for (char ch : cue) {
        const unsigned char c = static_cast<unsigned char>(ch);
        if ((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '-' || c == '.' ||
            c == '_' || c == '~') {
            o += ch;
        } else {
            char b[4];
            std::snprintf(b, sizeof b, "%%%02X", c);
            o += b;
        }
    }
    return o;
}

std::string webLinkPage(const std::string& title, const std::string& cue) {
    return R"html(<!doctype html>
<html lang="en">
<head>
<meta charset="utf-8">
<title>)html" +
           htmlEscaped(title) +
           R"html(</title>
<meta name="viewport" content="width=device-width, initial-scale=1">
<style>
html, body { margin: 0; background: #000; color: #aaa; font: 16px sans-serif; text-align: center; }
body { padding: 30vh 1em 0; }
a { color: #fff; }
</style>
</head>
<body>
<p id="note">Starting the game in pcsx-redux...</p>
<p><a id="go" href=")html" +
           htmlEscaped(kReduxLinkBase) +
           R"html(">Play it in pcsx-redux</a></p>
<p>pcsx-redux at )html" +
           htmlEscaped(kReduxLinkBase) +
           R"html( loads the game from this site, which has to send Access-Control-Allow-Origin (GitHub Pages does).</p>
<noscript><p>This page needs JavaScript to start the game.</p></noscript>
<script>
var redux = )html" +
           jsString(kReduxLinkBase) +
           R"html(;
var to = redux + '?cue=' + encodeURIComponent(new URL()html" +
           jsString(webLinkPath(cue)) + R"html(, location.href).href);
var go = document.getElementById('go');
var note = document.getElementById('note');
function isLocalHost(h) {
  h = h.toLowerCase().replace(/\.$/, '');
  if (h === 'localhost' || /\.localhost$/.test(h) || /\.local$/.test(h) || h === '[::1]' || h === '::1') return true;
  var m = /^(\d+)\.(\d+)\.\d+\.\d+$/.exec(h);
  if (!m) return false;
  var a = +m[1], b = +m[2];
  return a === 127 || a === 10 || (a === 172 && b >= 16 && b <= 31) || (a === 192 && b === 168) || (a === 169 && b === 254);
}
if (location.protocol === 'file:') {
  note.textContent = 'This game needs to be opened from a web server: put the folder on a web host.';
  go.hidden = true;
} else if (isLocalHost(location.hostname)) {
  note.textContent = 'This game has to be on a public web host: the browser blocks the public pcsx-redux site from reading a server on this computer or network.';
  go.href = to;
} else if (location.protocol === 'http:') {
  note.textContent = 'This game has to be served over https: pcsx-redux is an https site and the browser blocks it from reading a disc over http.';
  go.href = to;
} else {
  go.href = to;
  location.replace(to);
}
</script>
</body>
</html>
)html";
}

std::string writeWebLink(const fs::path& bin, const fs::path& out, const std::string& title) {
    std::error_code ec;
    fs::path cue = bin;
    cue.replace_extension(".cue");
    if (!fs::is_regular_file(bin, ec) || !fs::is_regular_file(cue, ec)) return "disc image not found: " + utf8(bin);
    if (std::string e = webDirError(out); !e.empty()) return e;
    const fs::path inBin = fs::weakly_canonical(bin, ec), inOut = fs::weakly_canonical(out, ec);
    if (std::mismatch(inOut.begin(), inOut.end(), inBin.begin(), inBin.end()).first == inOut.end())
        return "the disc image " + utf8(bin) + " is inside the web export folder " + utf8(out);
    // pcsx-redux fetches the cue's FILE relative to the cue's URL, where a # starts the fragment.
    const auto safe = [](const fs::path& p) {
        std::string n = utf8(p.filename());
        std::erase(n, '#');
        if (n.empty() || n[0] == '.') n = "Game" + n;
        return n;
    };
    const std::string binName = utf8(bin.filename()), binOut = safe(bin), cueOut = safe(cue);
    try {
        std::ifstream in(cue, std::ios::binary);
        std::string text((std::istreambuf_iterator<char>(in)), {});
        if (!in && !in.eof()) throw std::runtime_error("cannot read " + utf8(cue));
        if (binOut != binName)
            for (size_t at = 0; (at = text.find('"' + binName + '"', at)) != std::string::npos; at += binOut.size() + 2)
                text.replace(at, binName.size() + 2, '"' + binOut + '"');
        fs::create_directories(out);
        removeExported(out, kWebMarker);
        fs::create_directories(out / "game");
        const auto u8 = [](const std::string& s) { return fs::path(std::u8string(s.begin(), s.end())); };
        fs::copy_file(bin, out / "game" / u8(binOut), fs::copy_options::overwrite_existing);
        const auto write = [](const fs::path& file, const std::string& t) {
            std::ofstream f(file, std::ios::binary | std::ios::trunc);
            f << t;
            f.close();
            if (!f) throw std::runtime_error("cannot write " + utf8(file));
        };
        write(out / "game" / u8(cueOut), text);
        write(out / "index.html", webLinkPage(title, cueOut));
        write(out / kWebMarker, "game\nindex.html\n");
    } catch (const std::exception& e) {
        return e.what();
    }
    return {};
}

}  // namespace splash
