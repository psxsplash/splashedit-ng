#include <algorithm>
#include <cmath>
#include <cstdint>
#include <nlohmann/json.hpp>
#include <stdexcept>

#include "blocks.hh"

namespace splash {

namespace {

using json = nlohmann::json;
using ojson = nlohmann::ordered_json;

using K = BlockKind;
using F = BlockField;

// Version 2 added a block's "player".
constexpr int64_t kFormatVersion = 2;

[[noreturn]] void fail(const std::string& path, const std::string& what) {
    throw std::runtime_error(path + ": " + what);
}

// ---- JSON ---------------------------------------------------------------

void onlyKeys(const json& j, std::initializer_list<const char*> keys, const std::string& path, const std::string& at) {
    for (auto it = j.begin(); it != j.end(); ++it)
        if (std::none_of(keys.begin(), keys.end(), [&](const char* k) { return it.key() == k; }))
            fail(path, at + ": unknown key \"" + it.key() + "\"");
}

const json& arrayAt(const json& j, const char* key, const std::string& path, const std::string& at) {
    const json& a = j.at(key);
    if (!a.is_array()) fail(path, at + "." + key + ": not an array");
    return a;
}

std::string stringAt(const json& j, const char* key, const std::string& path, const std::string& at) {
    if (!j.contains(key)) fail(path, at + ": missing \"" + key + "\"");
    if (!j[key].is_string()) fail(path, at + "." + key + ": not a string");
    return j[key].get<std::string>();
}

Block readBlock(const json& j, const std::string& path, const std::string& at) {
    if (!j.is_object()) fail(path, at + ": not an object");
    onlyKeys(j, {"op", "field", "player", "args", "bodies"}, path, at);
    Block b;
    if (j.contains("op")) b.op = stringAt(j, "op", path, at);
    if (j.contains("field")) b.field = stringAt(j, "field", path, at);
    if (j.contains("player")) b.player = stringAt(j, "player", path, at);
    if (j.contains("args")) {
        const json& a = arrayAt(j, "args", path, at);
        for (size_t i = 0; i < a.size(); i++)
            b.args.push_back(readBlock(a[i], path, at + ".args[" + std::to_string(i) + "]"));
    }
    if (j.contains("bodies")) {
        const json& bs = arrayAt(j, "bodies", path, at);
        for (size_t i = 0; i < bs.size(); i++) {
            std::string bat = at + ".bodies[" + std::to_string(i) + "]";
            if (!bs[i].is_array()) fail(path, bat + ": not an array");
            std::vector<Block>& body = b.bodies.emplace_back();
            for (size_t k = 0; k < bs[i].size(); k++)
                body.push_back(readBlock(bs[i][k], path, bat + "[" + std::to_string(k) + "]"));
        }
    }
    return b;
}

float coord(const json& j, const char* key, const std::string& path, const std::string& at) {
    if (!j.contains(key)) return 0;
    if (!j[key].is_number()) fail(path, at + "." + key + ": not a number");
    return j[key].get<float>();
}

ojson coordJson(float v) {
    if (std::isfinite(v) && v == std::floor(v) && std::fabs(v) < 1e15f) return ojson(int64_t(v));
    return ojson(double(v));
}

ojson blockJson(const Block& b) {
    ojson o = ojson::object();
    o["op"] = b.op;
    if (!b.field.empty()) o["field"] = b.field;
    if (!b.player.empty()) o["player"] = b.player;
    if (!b.args.empty()) {
        ojson a = ojson::array();
        for (const Block& x : b.args) a.push_back(blockJson(x));
        o["args"] = std::move(a);
    }
    if (!b.bodies.empty()) {
        ojson bs = ojson::array();
        for (const std::vector<Block>& body : b.bodies) {
            ojson a = ojson::array();
            for (const Block& x : body) a.push_back(blockJson(x));
            bs.push_back(std::move(a));
        }
        o["bodies"] = std::move(bs);
    }
    return o;
}

}  // namespace

BlockScript parseBlocks(const std::string& text, const std::string& path) {
    json j;
    try {
        j = json::parse(text);
    } catch (const json::exception& e) {
        fail(path, e.what());
    }
    if (!j.is_object()) fail(path, "not a block script");
    if (!j.contains("format") || j["format"] != "splashedit-blocks") fail(path, "not a splashedit block script");
    if (!j.contains("version") || !j["version"].is_number_integer()) fail(path, "missing or invalid \"version\"");
    int64_t v = j["version"].get<int64_t>();
    if (v < 1 || v > kFormatVersion)
        fail(path,
             "format version " + std::to_string(v) + ", this build reads up to " + std::to_string(kFormatVersion));
    const std::string top = "file";
    onlyKeys(j, {"format", "version", "variables", "stacks"}, path, top);
    BlockScript s;
    if (j.contains("variables")) {
        const json& vs = arrayAt(j, "variables", path, top);
        for (size_t i = 0; i < vs.size(); i++) {
            std::string at = "variables[" + std::to_string(i) + "]";
            if (!vs[i].is_object()) fail(path, at + ": not an object");
            onlyKeys(vs[i], {"name", "value"}, path, at);
            s.variables.push_back({stringAt(vs[i], "name", path, at), stringAt(vs[i], "value", path, at)});
        }
    }
    if (j.contains("stacks")) {
        const json& ss = arrayAt(j, "stacks", path, top);
        for (size_t i = 0; i < ss.size(); i++) {
            std::string at = "stacks[" + std::to_string(i) + "]";
            if (!ss[i].is_object()) fail(path, at + ": not an object");
            onlyKeys(ss[i], {"x", "y", "blocks"}, path, at);
            BlockStack st;
            st.x = coord(ss[i], "x", path, at);
            st.y = coord(ss[i], "y", path, at);
            if (ss[i].contains("blocks")) {
                const json& bs = arrayAt(ss[i], "blocks", path, at);
                for (size_t k = 0; k < bs.size(); k++)
                    st.blocks.push_back(readBlock(bs[k], path, at + ".blocks[" + std::to_string(k) + "]"));
            }
            s.stacks.push_back(std::move(st));
        }
    }
    return s;
}

std::string saveBlocks(const BlockScript& s) {
    ojson j = ojson::object();
    j["format"] = "splashedit-blocks";
    // 1 unless a block has a player, so an editor from before players still opens the rest.
    auto players = [](const std::vector<Block>& list, auto& self) -> bool {
        for (const Block& b : list) {
            if (!b.player.empty() || self(b.args, self)) return true;
            for (const auto& body : b.bodies)
                if (self(body, self)) return true;
        }
        return false;
    };
    bool any = false;
    for (const BlockStack& st : s.stacks) any = any || players(st.blocks, players);
    j["version"] = any ? 2 : 1;
    ojson vs = ojson::array();
    for (const BlockVariable& v : s.variables) {
        ojson o = ojson::object();
        o["name"] = v.name;
        o["value"] = v.value;
        vs.push_back(std::move(o));
    }
    j["variables"] = std::move(vs);
    ojson ss = ojson::array();
    for (const BlockStack& st : s.stacks) {
        ojson o = ojson::object();
        o["x"] = coordJson(st.x);
        o["y"] = coordJson(st.y);
        ojson bs = ojson::array();
        for (const Block& b : st.blocks) bs.push_back(blockJson(b));
        o["blocks"] = std::move(bs);
        ss.push_back(std::move(o));
    }
    j["stacks"] = std::move(ss);
    return j.dump(2) + "\n";
}

}  // namespace splash
