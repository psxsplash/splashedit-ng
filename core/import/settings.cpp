#include "import/internal.hh"

namespace splash {

using namespace importimpl;

namespace {

// Same float handling as the scene files.
using json =
    nlohmann::basic_json<nlohmann::ordered_map, std::vector, std::string, bool, std::int64_t, std::uint64_t, float>;

const std::pair<const char*, UpAxis> kUpAxes[] = {{"file", UpAxis::File}, {"y", UpAxis::YUp}, {"z", UpAxis::ZUp}};
const std::pair<const char*, Normals> kNormals[] = {{"import", Normals::Import}, {"recompute", Normals::Recompute}};
const std::pair<const char*, DynamicLighting> kLighting[] = {{"auto", DynamicLighting::Auto},
                                                             {"on", DynamicLighting::On},
                                                             {"off", DynamicLighting::Off},
                                                             {"smooth", DynamicLighting::Smooth}};

template <typename E, size_t N>
E enumFrom(const json& j, const std::pair<const char*, E> (&table)[N], const std::string& key) {
    std::string s = j.get<std::string>();
    for (auto& [name, value] : table)
        if (s == name) return value;
    fail("unknown " + key + " '" + s + "'");
}
template <typename E, size_t N>
const char* enumTo(E v, const std::pair<const char*, E> (&table)[N]) {
    for (auto& [name, value] : table)
        if (v == value) return name;
    return table[0].first;
}

json settingsJson(const ImportSettings& s) {
    json j = {{"scale", s.scale},
              {"up", enumTo(s.up, kUpAxes)},
              {"normals", enumTo(s.normals, kNormals)},
              {"smoothingAngle", s.smoothingAngle},
              {"mergeMeshes", s.mergeMeshes},
              {"bitDepth", int(s.bitDepth)},
              {"lighting", enumTo(s.lighting, kLighting)},
              {"source", s.source}};
    // Only when set, so a sidecar without a target stays as it was.
    if (s.targetTriangles > 0) j["targetTriangles"] = s.targetTriangles;
    if (!s.convertUnits) j["convertUnits"] = false;
    if (s.bakeDetail) j["bakeDetail"] = true;
    if (s.bakeLost) j["bakeLost"] = true;
    if (s.targetTriangles > 0 && s.sourceTriangles > 0) j["sourceTriangles"] = s.sourceTriangles;
    if (!s.clipNames.empty()) {
        json names = json::object();
        for (const auto& [k, v] : s.clipNames) names[k] = v;
        j["clipNames"] = names;
    }
    if (!s.pivots.empty()) {
        json pivots = json::object();
        for (const auto& [k, v] : s.pivots) pivots[k] = {v.x, v.y, v.z};
        j["pivots"] = pivots;
    }
    if (!s.outputs.empty()) j["outputs"] = s.outputs;
    return j;
}

}  // namespace

fs::path importSettingsPath(const fs::path& model) {
    fs::path p = model;
    p += ".import.json";
    return p;
}

ImportSettings loadImportSettings(const fs::path& model) {
    ImportSettings s;
    const fs::path file = importSettingsPath(model);
    std::error_code ec;
    if (!fs::exists(file, ec)) return s;
    const std::string what = projectPath(file.filename());
    std::ifstream in(file, std::ios::binary);
    if (!in) fail("cannot open " + what);
    try {
        json j = json::parse(in);
        if (!j.is_object()) fail(what + ": not a JSON object");
        s.scale = j.value("scale", s.scale);
        s.convertUnits = j.value("convertUnits", s.convertUnits);
        s.bakeDetail = j.value("bakeDetail", s.bakeDetail);
        s.bakeLost = j.value("bakeLost", s.bakeLost);
        if (j.contains("up")) s.up = enumFrom(j["up"], kUpAxes, "up axis");
        if (j.contains("normals")) s.normals = enumFrom(j["normals"], kNormals, "normals");
        s.smoothingAngle = j.value("smoothingAngle", s.smoothingAngle);
        s.mergeMeshes = j.value("mergeMeshes", s.mergeMeshes);
        if (j.contains("bitDepth")) {
            int b = j["bitDepth"].get<int>();
            if (b != 4 && b != 8 && b != 16) fail(what + ": bit depth must be 4, 8 or 16");
            s.bitDepth = BitDepth(b);
        }
        if (j.contains("lighting")) s.lighting = enumFrom(j["lighting"], kLighting, "lighting");
        s.source = j.value("source", s.source);
        auto count = [&](const char* key, const char* name) {
            if (!j.contains(key)) return 0;
            const json& t = j[key];
            if (!t.is_number_integer() || t.get<std::int64_t>() < 0 || t.get<std::int64_t>() > 1000000000)
                fail(what + ": " + name + " must be a whole number, 0 or more");
            return t.get<int>();
        };
        s.targetTriangles = count("targetTriangles", "target triangles");
        s.sourceTriangles = count("sourceTriangles", "source triangles");
        if (j.contains("clipNames")) {
            const json& names = j["clipNames"];
            if (!names.is_object()) fail(what + ": clipNames must be an object");
            for (auto& [k, v] : names.items()) s.clipNames[k] = v.get<std::string>();
        }
        if (j.contains("pivots")) {
            const json& pivots = j["pivots"];
            if (!pivots.is_object()) fail(what + ": pivots must be an object");
            for (auto& [k, v] : pivots.items()) {
                if (!v.is_array() || v.size() != 3 || !v[0].is_number() || !v[1].is_number() || !v[2].is_number())
                    fail(what + ": the pivot of " + k + " must be three numbers");
                s.pivots[k] = Vec3{v[0].get<float>(), v[1].get<float>(), v[2].get<float>()};
            }
        }
        s.outputs = j.value("outputs", s.outputs);
        // It names folders to write in: only ones inside the project.
        for (size_t at = 0; !s.outputs.empty() && at <= s.outputs.size();) {
            const size_t end = std::min(s.outputs.find('/', at), s.outputs.size());
            const std::string part = s.outputs.substr(at, end - at);
            if (part != safeName(part)) fail(what + ": outputs must be folder names of letters, digits, - and _");
            at = end + 1;
        }
        json written = settingsJson(s);
        for (auto& [k, v] : j.items())
            if (!written.contains(k) && k != "targetTriangles" && k != "sourceTriangles" && k != "bakeDetail" &&
                k != "bakeLost" && k != "pivots" && k != "outputs")
                s.extra.push_back({k, v.dump()});
    } catch (const json::exception& e) {
        fail(what + ": " + e.what());
    } catch (const std::runtime_error& e) {
        fail(std::string(e.what()).rfind(what, 0) == 0 ? e.what() : what + ": " + e.what());
    }
    return s;
}

std::string importSettingsText(const ImportSettings& settings) {
    json j = settingsJson(settings);
    for (auto& [k, v] : settings.extra)
        if (!j.contains(k)) j[k] = json::parse(v);
    return j.dump(2) + "\n";
}

void saveImportSettings(const fs::path& model, const ImportSettings& settings) {
    const std::string text =
        importSettingsText(settings);  // before the file is opened, so a failure leaves it as it was
    const fs::path file = importSettingsPath(model);
    std::ofstream out(file, std::ios::binary);
    out << text;
    if (!out) fail("cannot write " + projectPath(file.filename()));
}

}  // namespace splash
