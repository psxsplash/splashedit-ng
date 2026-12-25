#include "scene/internal.hh"

namespace splash::sceneimpl {

[[noreturn]] void fail(const std::string& what) { throw std::runtime_error(what); }

json readJson(const fs::path& file) {
    std::ifstream in(file, std::ios::binary);
    if (!in) fail("cannot open " + file.string());
    try {
        return json::parse(in);
    } catch (const json::exception& e) {
        fail(file.string() + ": " + e.what());
    }
}

float f(const json& j) { return j.get<float>(); }

Vec3 vec3(const json& j) { return {f(j.at(0)), f(j.at(1)), f(j.at(2))}; }

json vec3(Vec3 v) { return json::array({v.x, v.y, v.z}); }

const std::initializer_list<std::pair<const char*, Blend>> kBlends = {{"opaque", Blend::Opaque},
                                                                      {"half", Blend::Half},
                                                                      {"add", Blend::Add},
                                                                      {"subtract", Blend::Subtract},
                                                                      {"addQuarter", Blend::AddQuarter}};
const std::initializer_list<std::pair<const char*, VertexColorMode>> kColorModes = {
    {"baked", VertexColorMode::Baked},
    {"flat", VertexColorMode::Flat},
    {"mesh", VertexColorMode::Mesh},
    {"painted", VertexColorMode::Painted}};

const std::initializer_list<std::pair<const char*, ColliderKind>> kColliderKinds = {
    {"none", ColliderKind::None}, {"static", ColliderKind::Static}, {"dynamic", ColliderKind::Dynamic}};

const std::initializer_list<std::pair<const char*, LightKind>> kLightKinds = {
    {"directional", LightKind::Directional}, {"point", LightKind::Point}, {"spot", LightKind::Spot}};

const std::initializer_list<std::pair<const char*, DynamicLighting>> kDynamicLighting = {
    {"auto", DynamicLighting::Auto},
    {"on", DynamicLighting::On},
    {"off", DynamicLighting::Off},
    {"smooth", DynamicLighting::Smooth}};

const std::initializer_list<std::pair<const char*, ShadowMode>> kShadowModes = {{"off", ShadowMode::Off},
                                                                                  {"blob", ShadowMode::Blob},
                                                                                  {"silhouette", ShadowMode::Silhouette}};

const std::initializer_list<std::pair<const char*, Facing>> kFacings = {
    {"none", Facing::None}, {"upright", Facing::Upright}, {"full", Facing::Full}};

const std::initializer_list<std::pair<const char*, VideoMode>> kVideoModes = {
    {"320x240", VideoMode::W320x240}, {"640x480i", VideoMode::W640x480i}};

const std::initializer_list<std::pair<const char*, SceneType>> kSceneTypes = {
    {"exterior", SceneType::Exterior}, {"interior", SceneType::Interior}};

const std::initializer_list<std::pair<const char*, PathMode>> kPathModes = {
    {"once", PathMode::Once}, {"loop", PathMode::Loop}, {"pingPong", PathMode::PingPong}};

const std::initializer_list<std::pair<const char*, NavPartition>> kPartitions = {
    {"watershed", NavPartition::Watershed}, {"monotone", NavPartition::Monotone}, {"layer", NavPartition::Layer}};

void readNav(const json& c, NavBakeSettings& n) {
    n.maxStepHeight = c.value("maxStepHeight", n.maxStepHeight);
    n.walkableSlopeAngle = c.value("walkableSlopeAngle", n.walkableSlopeAngle);
    n.cellSize = c.value("navCellSize", n.cellSize);
    n.cellHeight = c.value("navCellHeight", n.cellHeight);
    n.minRegionArea = c.value("navMinRegionArea", n.minRegionArea);
    n.mergeRegionArea = c.value("navMergeRegionArea", n.mergeRegionArea);
    n.maxSimplifyError = c.value("navMaxSimplifyError", n.maxSimplifyError);
    n.maxEdgeLength = c.value("navMaxEdgeLength", n.maxEdgeLength);
    if (c.contains("navPartitionMethod")) n.partition = enumFrom(c["navPartitionMethod"], kPartitions);
    n.detailSampleDist = c.value("navDetailSampleDist", n.detailSampleDist);
    n.detailMaxError = c.value("navDetailMaxError", n.detailMaxError);
    n.maxPlaneError = c.value("navMaxPlaneError", n.maxPlaneError);
}

void writeNav(json& j, const NavBakeSettings& n) {
    j["maxStepHeight"] = n.maxStepHeight;
    j["walkableSlopeAngle"] = n.walkableSlopeAngle;
    j["navCellSize"] = n.cellSize;
    j["navCellHeight"] = n.cellHeight;
    j["navMinRegionArea"] = n.minRegionArea;
    j["navMergeRegionArea"] = n.mergeRegionArea;
    j["navMaxSimplifyError"] = n.maxSimplifyError;
    j["navMaxEdgeLength"] = n.maxEdgeLength;
    j["navPartitionMethod"] = enumTo(n.partition, kPartitions);
    j["navDetailSampleDist"] = n.detailSampleDist;
    j["navDetailMaxError"] = n.detailMaxError;
    j["navMaxPlaneError"] = n.maxPlaneError;
}

// Keys of `in` that the writer does not produce for the value read from it.
ExtraKeys extrasOf(const json& in, const json& written) {
    ExtraKeys out;
    for (auto& [k, v] : in.items())
        if (!written.contains(k)) out.push_back({k, v.dump()});
    return out;
}

void putExtras(json& j, const ExtraKeys& extra) {
    for (auto& [k, v] : extra)
        if (!j.contains(k)) j[k] = json::parse(v);
}

// Reverb preset ids are saved by name (core/reverb.hh); 0 is not saved.
void putReverb(json& j, int id) {
    if (id > 0 && id < kReverbPresetCount) j["reverb"] = kReverbPresets[id].key;
}

int readReverb(const json& c, const std::string& where) {
    if (!c.contains("reverb")) return 0;
    int id = reverbFromKey(c["reverb"].get<std::string>());
    if (id < 0) fail(where + ": unknown reverb '" + c["reverb"].get<std::string>() + "'");
    return id;
}

void writeJson(const json& j, const fs::path& file) {
    std::ofstream out(file, std::ios::binary);
    if (!out) fail("cannot write " + file.string());
    out << j.dump(2) << '\n';
}

Quat mul(Quat a, Quat b) {
    return {a.w * b.x + a.x * b.w + a.y * b.z - a.z * b.y, a.w * b.y + a.y * b.w + a.z * b.x - a.x * b.z,
            a.w * b.z + a.z * b.w + a.x * b.y - a.y * b.x, a.w * b.w - a.x * b.x - a.y * b.y - a.z * b.z};
}

// The version only changes when an older build would read a file wrong.
// Additions it can skip keep version 1, and their keys survive a save.
void checkVersion(const json& j, const fs::path& file) {
    if (!j.contains("version") || !j["version"].is_number_integer())
        fail(file.string() + ": missing or invalid \"version\"");
    auto v = j["version"].get<int64_t>();
    if (v < 1 || v > kFormatVersion)
        fail(file.string() + ": format version " + std::to_string(v) + ", this build reads up to " +
             std::to_string(kFormatVersion));
}

}  // namespace splash::sceneimpl
