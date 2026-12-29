#include "bvh.hh"
#include "facing.hh"
#include "test_helpers.hh"

using namespace edtest;

namespace fs = std::filesystem;

// Meshes that face the camera (core/facing.hh, MeshComponent::facing).
namespace facingtest {
using splash::Quat;
using splash::Vec3;

constexpr float kPi = 3.14159265f;
Quat mul(Quat a, Quat b) {
    return {a.w * b.x + a.x * b.w + a.y * b.z - a.z * b.y, a.w * b.y - a.x * b.z + a.y * b.w + a.z * b.x,
            a.w * b.z + a.x * b.y - a.y * b.x + a.z * b.w, a.w * b.w - a.x * b.x - a.y * b.y - a.z * b.z};
}
// Unity's order: roll, then pitch, then yaw. Degrees.
Quat turn(float yaw, float pitch = 0, float roll = 0) {
    const float k = kPi / 360;
    return mul(mul({0, std::sin(yaw * k), 0, std::cos(yaw * k)}, {std::sin(pitch * k), 0, 0, std::cos(pitch * k)}),
               {0, 0, std::sin(roll * k), std::cos(roll * k)});
}
bool same(Vec3 a, Vec3 b, float eps = 2e-3f) {
    return std::fabs(a.x - b.x) < eps && std::fabs(a.y - b.y) < eps && std::fabs(a.z - b.z) < eps;
}
bool sameTurn(Quat a, Quat b) {
    for (Vec3 v : {Vec3{1, 0, 0}, Vec3{0, 1, 0}, Vec3{0, 0, 1}})
        if (!same(splash::rotate(a, v), splash::rotate(b, v))) return false;
    return true;
}

// A sign: a 2 x 3 quad standing on its origin, its front +Z.
void writeSign(const fs::path& project) {
    fs::create_directories(project / "meshes");
    std::ofstream(project / "meshes" / "sign.mesh")
        << R"({"format":"splashedit-ng/mesh","version":1,"positions":[1,0,0,-1,0,0,1,3,0,-1,3,0],"normals":[0,0,1,0,0,1,0,0,1,0,0,1],)"
        << R"("uv":[0,0,1,0,0,1,1,1],"submeshes":[[0,1,3,0,3,2]]})";
}
splash::Object sign(const std::string& name, splash::Facing f, Vec3 at, Quat q) {
    splash::Object o;
    o.name = name;
    o.transform.position = at;
    o.transform.rotation = q;
    o.mesh.emplace();
    o.mesh->mesh = "meshes/sign.mesh";
    o.mesh->materials.emplace_back();
    o.mesh->facing = f;
    return o;
}
int32_t i32At(const std::vector<uint8_t>& d, size_t at) {
    int32_t v;
    std::memcpy(&v, d.data() + at, 4);
    return v;
}
std::vector<uint8_t> bytesOf(const fs::path& p) {
    std::ifstream in(p, std::ios::binary);
    return {std::istreambuf_iterator<char>(in), {}};
}
}  // namespace facingtest

void testFacingTurn() {
    using namespace facingtest;
    using splash::Facing;
    // The camera's axes give its rotation back.
    for (float yaw : {0.f, 40.f, 90.f, 179.f, 180.f, -120.f})
        for (float pitch : {0.f, 60.f, -90.f}) {
            const Quat q = turn(yaw, pitch, 15);
            CHECK(sameTurn(splash::axesRotation(splash::rotate(q, {1, 0, 0}), splash::rotate(q, {0, 1, 0}),
                                                splash::rotate(q, {0, 0, 1})),
                           q));
        }
    // Tilt and roll stay, the heading goes; a front that points straight down
    // or up has the heading of its top.
    for (float yaw : {0.f, 35.f, 170.f, -100.f}) {
        CHECK(sameTurn(splash::withoutHeading(turn(yaw)), turn(0)));
        CHECK(sameTurn(splash::withoutHeading(turn(yaw, 25, -40)), turn(0, 25, -40)));
        CHECK(sameTurn(splash::withoutHeading(turn(yaw, 90)), turn(0, 90)));
        CHECK(sameTurn(splash::withoutHeading(turn(yaw, -90)), turn(0, -90)));
    }
    const Vec3 at{4, 1, -2};
    for (float yaw : {0.f, 70.f, -150.f})
        for (float pitch : {0.f, 30.f, -50.f})
            for (float own : {0.f, 110.f}) {
                const Quat cam = turn(yaw, pitch);
                const Vec3 look = splash::rotate(cam, {0, 0, 1});
                const splash::Object up = sign("Up", Facing::Upright, at, turn(own)),
                                     full = sign("Full", Facing::Full, at, turn(own));
                const auto flat = [&](const splash::Object& o) {
                    splash::Scene s;
                    s.objects.push_back(o);
                    splash::FlatObject fo = splash::flatten(s)[0];
                    fo.object = &o;
                    return fo;
                };
                const splash::FlatObject u = splash::facedObject(flat(up), cam),
                                         f = splash::facedObject(flat(full), cam);
                CHECK(same(splash::rotate(u.worldRotation, {0, 1, 0}), {0, 1, 0}));
                CHECK(same(splash::rotate(u.worldRotation, {0, 0, 1}), splash::normalized(Vec3{-look.x, 0, -look.z})));
                CHECK(same(splash::rotate(f.worldRotation, {0, 0, 1}), look * -1.f));
                CHECK(same(splash::rotate(f.worldRotation, {0, 1, 0}), splash::rotate(cam, {0, 1, 0})));
                CHECK(same(u.localToWorld.position(), at) && same(f.localToWorld.position(), at));
                // Off: the object as it is.
                splash::Object off = up;
                off.mesh->facing = Facing::None;
                CHECK(sameTurn(splash::facedObject(flat(off), cam).worldRotation, turn(own)));
            }
}

void testFacingBounds() {
    using namespace facingtest;
    using splash::Facing;
    const Vec3 corners[4] = {{1, 0, 0}, {-1, 0, 0}, {1, 3, 0}, {-1, 3, 0}};
    const splash::Object o = sign("S", Facing::Upright, {5, 2, 7}, turn(20, 10, 5));
    splash::Scene s;
    s.objects.push_back(o);
    const splash::FlatObject fo = splash::flatten(s)[0];
    for (Facing f : {Facing::Upright, Facing::Full}) {
        const splash::Bounds b = splash::facingBounds(f, fo.localToWorld, corners, 4);
        splash::Object turned = o;
        turned.mesh->facing = f;
        splash::FlatObject placed = fo;
        placed.object = &turned;
        Vec3 lo{1e9f, 1e9f, 1e9f}, hi{-1e9f, -1e9f, -1e9f};
        bool inside = true;
        for (int yaw = 0; yaw < 360; yaw += 5)
            for (int pitch = -90; pitch <= 90; pitch += 10) {
                const splash::FlatObject d = splash::facedObject(placed, turn(float(yaw), float(pitch)));
                for (Vec3 c : corners) {
                    const Vec3 p = d.localToWorld.point(c);
                    lo = splash::vmin(lo, p), hi = splash::vmax(hi, p);
                    const Vec3 mn = b.min(), mx = b.max();
                    inside &= p.x > mn.x - 1e-3f && p.y > mn.y - 1e-3f && p.z > mn.z - 1e-3f && p.x < mx.x + 1e-3f &&
                              p.y < mx.y + 1e-3f && p.z < mx.z + 1e-3f;
                }
            }
        CHECK(inside);
        // And no wider than it has to be, about the turn.
        CHECK(std::fabs((hi.x - lo.x) - b.size().x) < 0.05f && std::fabs((hi.z - lo.z) - b.size().z) < 0.05f);
        if (f == Facing::Upright) CHECK(std::fabs((hi.y - lo.y) - b.size().y) < 1e-3f);
    }
}

void testFacingFile() {
    using namespace facingtest;
    using splash::Facing;
    const fs::path dir = fs::temp_directory_path() / "splashedit_facing_file";
    fs::remove_all(dir);
    fs::create_directories(dir);
    splash::Scene s;
    s.objects = {sign("Off", Facing::None, {}, {}), sign("Up", Facing::Upright, {}, {}),
                 sign("Full", Facing::Full, {}, {})};
    splash::saveScene(s, dir / "a.scene");
    const std::vector<uint8_t> raw = bytesOf(dir / "a.scene");
    const std::string text(raw.begin(), raw.end());
    CHECK(text.find("\"facing\": \"upright\"") != std::string::npos &&
          text.find("\"facing\": \"full\"") != std::string::npos);
    CHECK(text.find("\"facing\": \"none\"") == std::string::npos);
    const splash::Scene back = splash::loadScene(dir / "a.scene");
    CHECK(back.objects[0].mesh->facing == Facing::None && back.objects[1].mesh->facing == Facing::Upright &&
          back.objects[2].mesh->facing == Facing::Full);
    CHECK(back.objects[1].mesh->extra.empty());
    fs::remove_all(dir);
}

// The pack: the two flag bits, an AABB that holds every turn, the BVH boxes
// with it, and light that does not depend on the way the object was placed.
void testFacingExport() {
    using namespace facingtest;
    using splash::Facing;
    const fs::path dir = fs::temp_directory_path() / "splashedit_facing_export";
    fs::remove_all(dir);
    writeSign(dir);
    splash::Scene s;
    s.objects = {sign("Off", Facing::None, {0, 0, 0}, turn(90)), sign("Up", Facing::Upright, {10, 0, 0}, turn(90)),
                 sign("Up2", Facing::Upright, {20, 0, 0}, turn(200)), sign("Full", Facing::Full, {30, 0, 0}, turn(90)),
                 sign("Skinned", Facing::Full, {40, 0, 0}, turn(0))};
    s.objects[4].mesh->facing = Facing::Upright;
    s.objects[4].decal.emplace();  // cannot turn: its pieces lie on something
    splash::Object sun;
    sun.name = "Sun";
    sun.transform.rotation = turn(30, 40);
    sun.light.emplace();
    sun.light->kind = splash::LightKind::Directional;
    s.objects.push_back(sun);
    const splash::ExportResult r = splash::exportSplashpack(s, dir, dir / "out.splashpack");
    for (const std::string& e : r.errors) std::printf("facing export: %s\n", e.c_str());
    CHECK(r.ok());
    int warned = 0;
    for (const std::string& w : r.warnings)
        warned += w == "Skinned: a decal does not turn to the camera on the console; its Face camera is left out";
    CHECK(warned == 1);
    const std::vector<uint8_t> d = bytesOf(dir / "out.splashpack");
    CHECK(d.size() > 1000);
    if (d.size() <= 1000) return;
    // The first object's record: position (0, 0, 0), then a quarter turn, 5 polys... found by its flags row.
    const int version = d[2] | d[3] << 8, luas = d[4] | d[5] << 8;
    const size_t header = version >= 33   ? 176
                          : version == 32 ? 172
                          : version >= 30 ? 168
                          : version == 29 ? 164
                          : version == 28 ? 160
                          : version >= 25 ? 156
                          : version == 24 ? 148
                                          : 144;
    const size_t at = header + 8 * size_t(luas);
    const auto flags = [&](size_t i) { return uint32_t(i32At(d, at + 92 * i + 56)); };
    CHECK((flags(0) >> 18 & 3) == 0 && (flags(1) >> 18 & 3) == 1 && (flags(2) >> 18 & 3) == 1 &&
          (flags(3) >> 18 & 3) == 2 && (flags(4) >> 18 & 3) == 0);
    // Its own rotation is in the record all the same: m02 is the sine of the heading.
    CHECK(std::abs(i32At(d, at + 92 + 16 + 8) - 4096) <= 1);
    const auto box = [&](size_t i, int k) { return i32At(d, at + 92 * i + 68 + 4 * size_t(k)); };  // min xyz, max xyz
    const int m = 41;                                                                   // a metre, 4096 / 100
    CHECK(box(0, 3) - box(0, 0) <= 2 && std::abs(box(0, 5) - box(0, 2) - 2 * m) <= 2);  // side on
    for (size_t i : {1, 2}) {
        CHECK(std::abs(box(i, 3) - box(i, 0) - 2 * m) <= 2 && std::abs(box(i, 5) - box(i, 2) - 2 * m) <= 2);
        CHECK(std::abs(box(i, 1) + 3 * m) <= 3 && std::abs(box(i, 4)) <= 1);
    }
    const int ball = int(std::lround(2 * std::sqrt(10.0) * 40.96));
    for (int k = 0; k < 3; k++) CHECK(std::abs(box(3, k + 3) - box(3, k) - ball) <= 2);
    // The tree's leaves hold those boxes: the whole of it reaches the last ball's edge.
    CHECK(!r.stats.bvhBoxes.empty());
    if (!r.stats.bvhBoxes.empty()) {
        CHECK(r.stats.bvhBoxes[0].hi.y > 3.1f && r.stats.bvhBoxes[0].lo.y < -3.1f);
        bool upright = false;
        for (const auto& b : r.stats.bvhBoxes)
            if (b.leaf) upright |= b.lo.x <= 9.001f && b.hi.x >= 10.999f && b.lo.z <= -0.999f && b.hi.z >= 0.999f;
        CHECK(upright);
    }
    // Both upright signs have the same colours whatever their heading; Off,
    // whose front is edge-on to neither, is another.
    const std::vector<splash::FlatObject> flats = splash::flatten(s);
    const splash::Mesh mesh = splash::loadMesh(dir / "meshes" / "sign.mesh");
    const auto colour = [&](size_t i) { return splash::exportVertexColors(flats, flats[i], mesh, {0, 0, 0}).at(0); };
    CHECK(same(colour(1), colour(2)));
    CHECK(colour(1).x > 0.05f && !same(colour(1), colour(0), 0.02f));
    fs::remove_all(dir);
}

// Rooms: the sign is in the room it stands in, though the box it turns in
// reaches past both ends of a narrow neighbour's nearer centre.
void testFacingRooms() {
    using namespace facingtest;
    const fs::path dir = fs::temp_directory_path() / "splashedit_facing_rooms";
    fs::remove_all(dir);
    writeSign(dir);
    splash::Scene s;
    s.objects = {sign("Full", splash::Facing::Full, {-1, 0, 0}, turn(0))};
    const auto room = [&](const char* name, Vec3 at, Vec3 size) {
        splash::Object o;
        o.name = name;
        o.transform.position = at;
        o.room.emplace();
        o.room->size = size;
        o.room->offset = {};
        s.objects.push_back(o);
    };
    room("Long", {-10, 2, 0}, {20, 4, 20});
    room("Narrow", {2, 2, 0}, {4, 4, 20});
    const splash::ExportResult r = splash::exportSplashpack(s, dir, dir / "out.splashpack");
    CHECK(r.ok() && r.stats.rooms.size() == 2);
    if (r.stats.rooms.size() == 2) CHECK(r.stats.rooms[0].triRefs == 2 && r.stats.rooms[1].triRefs == 0);
    fs::remove_all(dir);
}

TEST(Facing, testFacingRooms) { testFacingRooms(); }
TEST(Facing, testFacingTurn) { testFacingTurn(); }
TEST(Facing, testFacingBounds) { testFacingBounds(); }
TEST(Facing, testFacingFile) { testFacingFile(); }
TEST(Facing, testFacingExport) { testFacingExport(); }
