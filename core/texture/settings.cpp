#include <cstdio>
#include <fstream>
#include <iterator>
#include <nlohmann/json.hpp>
#include <stdexcept>
#include <system_error>

#include "texture.hh"

namespace splash {

namespace {

[[noreturn]] void settingsError(const std::filesystem::path& f, const std::string& what) {
    throw std::runtime_error(f.string() + ": " + what);
}

int hexDigit(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

}  // namespace

std::filesystem::path textureSettingsPath(const std::filesystem::path& image) {
    std::filesystem::path p = image;
    p += kTextureSettingsSuffix;
    return p;
}

TextureSettings parseTextureSettings(const std::string& text, const std::filesystem::path& file) {
    nlohmann::json j;
    try {
        j = nlohmann::json::parse(text);
    } catch (const std::exception& ex) {
        settingsError(file, std::string("not JSON: ") + ex.what());
    }
    if (!j.is_object()) settingsError(file, "not a JSON object");
    if (!j.contains("version") || !j["version"].is_number_integer() || j["version"].get<int>() != 1)
        settingsError(file, "version must be 1");
    TextureSettings s;
    if (!j.contains("transparent") || j["transparent"].is_null()) return s;
    const std::string hex = j["transparent"].is_string() ? j["transparent"].get<std::string>() : std::string();
    bool good = hex.size() == 7 && hex[0] == '#';
    for (size_t i = 1; good && i < 7; i++) good = hexDigit(hex[i]) >= 0;
    if (!good) settingsError(file, "\"transparent\" must be a \"#rrggbb\" colour");
    TextureKey key;
    for (size_t c = 0; c < 3; c++) key[c] = uint8_t(hexDigit(hex[1 + c * 2]) * 16 + hexDigit(hex[2 + c * 2]));
    s.transparent = key;
    return s;
}

TextureSettings loadTextureSettings(const std::filesystem::path& image) {
    const std::filesystem::path f = textureSettingsPath(image);
    std::error_code ec;
    if (!std::filesystem::exists(f, ec)) return {};
    std::ifstream in(f, std::ios::binary);
    if (!in) settingsError(f, "cannot open");
    return parseTextureSettings(std::string(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()), f);
}

std::string textureKeyHex(const TextureKey& key) {
    char buf[8];
    std::snprintf(buf, sizeof buf, "#%02x%02x%02x", key[0], key[1], key[2]);
    return buf;
}

std::string textureSettingsJson(const TextureSettings& s) {
    nlohmann::ordered_json j;
    j["version"] = 1;
    if (s.transparent) j["transparent"] = textureKeyHex(*s.transparent);
    return j.dump(2) + "\n";
}

void applyTextureSettings(const TextureSettings& s, uint8_t* rgba, size_t texels) {
    if (!s.transparent) return;
    const TextureKey& k = *s.transparent;
    for (uint8_t* p = rgba; texels > 0; texels--, p += 4)
        if (p[0] == k[0] && p[1] == k[1] && p[2] == k[2]) p[3] = 0;
}

}  // namespace splash
