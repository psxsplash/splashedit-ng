#pragma once

// Shared internals of the scene reader and writer (core/scene/*.cpp). Not public API.

#include "scene.hh"
#include "reverb.hh"

#include <algorithm>
#include <cmath>
#include <cctype>
#include <charconv>
#include <fstream>
#include <functional>
#include <map>
#include <sstream>
#include <stdexcept>

#include <nlohmann/json.hpp>

namespace splash {

// Floats parse with strtof and print as the shortest 32-bit round trip, so a
// value goes file -> float without passing through double (no double rounding).
using json = nlohmann::basic_json<nlohmann::ordered_map, std::vector, std::string, bool, std::int64_t,
                                  std::uint64_t, float>;
namespace fs = std::filesystem;

namespace sceneimpl {

[[noreturn]] void fail(const std::string& what);

template <typename E>
E enumFrom(const json& j, std::initializer_list<std::pair<const char*, E>> table) {
    std::string s = j.get<std::string>();
    for (auto& [name, value] : table)
        if (s == name) return value;
    fail("unknown value '" + s + "'");
}

template <typename E>
const char* enumTo(E v, std::initializer_list<std::pair<const char*, E>> table) {
    for (auto& [name, value] : table)
        if (v == value) return name;
    return "?";
}

extern const std::initializer_list<std::pair<const char*, VertexColorMode>> kColorModes;
extern const std::initializer_list<std::pair<const char*, Blend>> kBlends;
extern const std::initializer_list<std::pair<const char*, ColliderKind>> kColliderKinds;
extern const std::initializer_list<std::pair<const char*, LightKind>> kLightKinds;
extern const std::initializer_list<std::pair<const char*, DynamicLighting>> kDynamicLighting;
extern const std::initializer_list<std::pair<const char*, ShadowMode>> kShadowModes;
extern const std::initializer_list<std::pair<const char*, Facing>> kFacings;
extern const std::initializer_list<std::pair<const char*, VideoMode>> kVideoModes;
extern const std::initializer_list<std::pair<const char*, SceneType>> kSceneTypes;
extern const std::initializer_list<std::pair<const char*, PathMode>> kPathModes;
extern const std::initializer_list<std::pair<const char*, NavPartition>> kPartitions;

json readJson(const fs::path& file);
float f(const json& j);
Vec3 vec3(const json& j);
json vec3(Vec3 v);
void readNav(const json& c, NavBakeSettings& n);
void writeNav(json& j, const NavBakeSettings& n);
ExtraKeys extrasOf(const json& in, const json& written);
void putExtras(json& j, const ExtraKeys& extra);
json writeMaterial(const Material& mat);
json writeMesh(const MeshComponent& m);
json writeSkin(const SkinComponent& sk);
json writeCollider(const ColliderComponent& c);
json writeScript(const ScriptComponent& sc);
json writeLight(const LightComponent& l);
json writePlayer(const PlayerComponent& pc);
json writeNavigation(const NavigationComponent& nc);
void putReverb(json& j, int id);
int readReverb(const json& c, const std::string& where);
extern const char* const kTriggerShapes[3];  // by TriggerShape
extern const char* const kRoomStarts[3];     // by RoomStart
json writeTrigger(const TriggerComponent& t);
TriggerShape readShape(const json& c, const std::string& where);  // "shape", box without one
extern const char* const kHitGroupNames[8];                       // by bit of HitBoxComponent::hits
json writeHitBox(const HitBoxComponent& h);
json writeRoom(const RoomComponent& r);
json writeWalkoff(const WalkoffComponent& w);
json writeFixedCamera(const FixedCameraComponent& fc);
json writePortal(const PortalComponent& p);
json writeInteractable(const InteractableComponent& it);
json writeAgent(const AgentComponent& ag);
json writePath(const PathComponent& p);
json writeFollowPath(const FollowPathComponent& f);
json writeParticles(const ParticleEmitterComponent& p);
json writeTerrain(const TerrainComponent& t);
json writeDecal(const DecalComponent& d);
json writeAudio(const AudioComponent& a);
Object readObject(const json& j);
json writeObject(const Object& o);
void writeJson(const json& j, const fs::path& file);
Quat mul(Quat a, Quat b);
json writeMemCard(const MemCardSettings& mc);
MemCardSettings readMemCard(const json& j);
json writeFog(const FogSettings& fog);
json writeSettings(const SceneSettings& st);
json writeFont(const UIFont& fo);
UIFont readFont(const json& j);
json writeSpriteSheet(const SpriteSheet& s);
SpriteSheet readSpriteSheet(const json& j);
json writeTilemap(const Tilemap& t);
Tilemap readTilemap(const json& j);
json writeCanvas(const UICanvas& c);
UICanvas readCanvas(const json& j);
json writeCutscene(const Cutscene& c);
json writeAnimation(const Animation& a);
Cutscene readCutscene(const json& j);
Animation readAnimation(const json& j);
json writeTimelineEvent(const TimelineEvent& e);
TimelineEvent readTimelineEvent(const json& j);
void checkVersion(const json& j, const fs::path& file);

}  // namespace sceneimpl

}  // namespace splash
