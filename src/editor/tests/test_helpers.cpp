#include "test_helpers.hh"

namespace edtest {

int g_failures = 0;
int g_checks = 0;
std::filesystem::path g_outDir = EDITOR_TESTS_OUT_DIR;

namespace {

// The count the old runner printed at the end, for comparing a whole run.
class CheckCount : public ::testing::Environment {
  public:
    void TearDown() override { std::printf("editor_tests: %d checks\n", g_checks); }
};

[[maybe_unused]] ::testing::Environment* const g_checkCount = ::testing::AddGlobalTestEnvironment(new CheckCount);

}  // namespace

splash::Object named(const char* name, float x) {
    splash::Object o;
    o.name = name;
    o.transform.position = {x, 0, 0};
    return o;
}

splash::Scene sample() {
    splash::Scene s;
    s.objects.push_back(named("A", 1));
    splash::Object b = named("B", 2);
    b.children.push_back(named("B1", 3));
    s.objects.push_back(b);
    s.objects.push_back(named("C", 4));
    return s;
}

void setX(editor::Document& d, const editor::ObjectPath& p, float x, const std::string& key) {
    d.edit(p, [&](splash::Object& o) { o.transform.position.x = x; }, key);
}

void addBox(editor::PickMesh& m, int object, splash::Vec3 c, float h) {
    splash::Vec3 v[8];
    for (int i = 0; i < 8; ++i) v[i] = {c.x + (i & 1 ? h : -h), c.y + (i & 2 ? h : -h), c.z + (i & 4 ? h : -h)};
    const int f[6][4] = {{0, 1, 3, 2}, {4, 5, 7, 6}, {0, 1, 5, 4}, {2, 3, 7, 6}, {0, 2, 6, 4}, {1, 3, 7, 5}};
    size_t first = m.positions.size() / 3;
    for (auto& q : f) {
        m.positions.insert(m.positions.end(), {v[q[0]], v[q[1]], v[q[2]]});
        m.positions.insert(m.positions.end(), {v[q[0]], v[q[2]], v[q[3]]});
    }
    m.ranges.push_back({object, first, 12});
}

bool near(float a, float b) { return std::fabs(a - b) < 1e-4f; }

bool nearV(splash::Vec3 a, splash::Vec3 b, float eps) {
    return std::fabs(a.x - b.x) < eps && std::fabs(a.y - b.y) < eps && std::fabs(a.z - b.z) < eps;
}

std::vector<uint8_t> helloFrame(uint32_t scene, uint16_t seq, uint32_t magic) {
    rl::HelloPayload hp;
    hp.sceneHash = scene;
    hp.tiebreak = 0x1234;
    hp.magic = magic;
    return rl::encodeFrame(rl::Hello, rl::packHello(hp), rl::kNoSlot, seq);
}

std::vector<rl::HelloAckPayload> acksIn(const std::vector<rl::Frame>& frames) {
    std::vector<rl::HelloAckPayload> v;
    for (const rl::Frame& f : frames)
        if (f.type == rl::HelloAck)
            if (std::optional<rl::HelloAckPayload> a = rl::parseHelloAck(f.payload)) v.push_back(*a);
    return v;
}

void wireIn(rl::Hub& h, int conn, rl::WireCodec& codec, const std::vector<uint8_t>& bytes, size_t chunk, double now) {
    for (size_t at = 0; at < bytes.size(); at += chunk) {
        std::vector<uint8_t> psnl;
        codec.decode(bytes.data() + at, std::min(chunk, bytes.size() - at), psnl);
        if (!psnl.empty()) h.receive(conn, psnl.data(), psnl.size(), now);
    }
}

splash::Block blk(const char* op, const char* field, std::vector<splash::Block> args,
                  std::vector<std::vector<splash::Block>> bodies) {
    return {op, field, std::move(args), std::move(bodies), {}};
}

splash::Block bnum(const char* v) { return blk("number", v); }

splash::BlockScript blockScript(std::vector<splash::BlockVariable> vars,
                                std::vector<std::vector<splash::Block>> stacks) {
    splash::BlockScript s;
    s.variables = std::move(vars);
    for (auto& st : stacks) s.stacks.push_back({0, 0, std::move(st)});
    return s;
}

float blkWidth(std::string_view s) { return 7.0f * float(s.size()); }

bool blkInside(const editor::blk::Rect& a, const editor::blk::Rect& b) {
    return a.x0 >= b.x0 && a.y0 >= b.y0 && a.x1 <= b.x1 && a.y1 <= b.y1;
}

std::string robotGltf(float red, bool twoTriangles) {
    const char* buf =
        twoTriangles
            ? "AAAAAAAAAAAAAAAAAACAPwAAAAAAAAAAAAAAAAAAgD8AAAAAAAAAAAAAAAAAAIA/AACAPwAAAAAAAIA/AAAAAAAAgD8AAIA/"
            : "AAAAAAAAAAAAAAAAAACAPwAAAAAAAAAAAAAAAAAAgD8AAAAA";
    const int n = twoTriangles ? 6 : 3;
    return std::string(R"({"asset":{"version":"2.0"},"scene":0,"scenes":[{"nodes":[0]}],
"nodes":[{"name":"Body","mesh":0,"translation":[1,0,0],"children":[1]},
 {"name":"Arm","mesh":0,"translation":[0.5,1,2],"rotation":[0,0.70710678,0,0.70710678]}],
"materials":[{"pbrMetallicRoughness":{"baseColorFactor":[)") +
           std::to_string(red) + R"(,1,1,1]}}],
"meshes":[{"primitives":[{"attributes":{"POSITION":0},"material":0}]}],
"accessors":[{"bufferView":0,"componentType":5126,"count":)" +
           std::to_string(n) + R"(,"type":"VEC3","min":[0,0,0],"max":[1,1,)" + (twoTriangles ? "1" : "0") + R"(]}],
"bufferViews":[{"buffer":0,"byteLength":)" +
           std::to_string(n * 12) + R"(}],
"buffers":[{"byteLength":)" +
           std::to_string(n * 12) + R"(,"uri":"data:application/octet-stream;base64,)" + buf + R"("}]})";
}

splash::NavMesh bakePlane(float size, std::vector<std::string>& errors) {
    const float h = size / 2;
    static std::vector<splash::Vec3> pos;
    pos = {{-h, 0, -h}, {-h, 0, h}, {h, 0, h}, {h, 0, -h}};
    splash::NavInputObject in{true,
                              false,
                              splash::Mat34::trs({0, 0, 0}, splash::Quat{0, 0, 0, 1}, {1, 1, 1}),
                              &pos,
                              {0, 1, 2, 0, 2, 3},
                              splash::Bounds({0, 0, 0}, {size, 0, size})};
    return splash::buildNavRegions({in}, splash::NavBuildParams{}, {0, 0, 0}, errors);
}

bool hasItem(const lua::Completions& c, const char* label, lua::ItemKind kind) {
    for (const lua::Completion& i : c.items)
        if (i.label == label && i.kind == kind) return true;
    return false;
}

bool near3(const editor::KeyValue& v, float x, float y, float z) {
    return std::fabs(v[0] - x) < 1e-4f && std::fabs(v[1] - y) < 1e-4f && std::fabs(v[2] - z) < 1e-4f;
}

splash::CutsceneTrack trackOf(splash::TrackType type, std::initializer_list<std::pair<int, float>> keys,
                              splash::Interp interp) {
    splash::CutsceneTrack t;
    t.type = type;
    t.target = "A";
    for (auto [f, v] : keys) {
        splash::Keyframe k;
        k.frame = f;
        k.value = {v, 2 * v, 0};
        k.interp = interp;
        t.keyframes.push_back(k);
    }
    return t;
}

std::set<std::string> importTemps() {
    std::set<std::string> r;
    std::error_code ec;
    for (std::filesystem::directory_iterator it(std::filesystem::temp_directory_path(ec), ec), end; !ec && it != end;
         it.increment(ec))
        if (it->path().filename().string().rfind("splashedit-import-", 0) == 0)
            r.insert(it->path().filename().string());
    return r;
}

std::string fileBytes(const std::filesystem::path& p) {
    std::ifstream in(p, std::ios::binary);
    return std::string((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
}

void makeTextFile(const std::filesystem::path& p, const std::string& text) {
    std::filesystem::create_directories(p.parent_path());
    std::ofstream(p, std::ios::binary) << text;
}

int compiledBlocks(const std::vector<std::string>& sources) {
    int compiled = 0;
    for (const std::string& src : sources) {
        try {
            splash::compileLua(src, "blocks.lua");
            compiled++;
        } catch (const std::exception& e) {
            std::fprintf(stderr, "  blocks: does not compile: %s\n%s", e.what(), src.c_str());
        }
    }
    return compiled;
}

bool samePoints(const std::vector<splash::Vec3>& a, const std::vector<splash::Vec3>& b) {
    bool ok = !a.empty() && a.size() == b.size();
    for (size_t i = 0; ok && i < a.size(); ++i) ok = nearV(a[i], b[i], 1e-4f);
    if (!ok)
        for (size_t i = 0; i < a.size() && i < b.size(); ++i)
            std::fprintf(stderr, "  %zu: (%g %g %g) vs (%g %g %g)\n", i, a[i].x, a[i].y, a[i].z, b[i].x, b[i].y,
                         b[i].z);
    return ok;
}

splash::Object* findNamed(splash::Scene& sc, const std::string& name) {
    std::function<splash::Object*(std::vector<splash::Object>&)> walk =
        [&](std::vector<splash::Object>& v) -> splash::Object* {
        for (splash::Object& o : v) {
            if (o.name == name) return &o;
            if (splash::Object* c = walk(o.children)) return c;
        }
        return nullptr;
    };
    return walk(sc.objects);
}

splash::Scene spriteTestScene(const std::filesystem::path& project) {
    namespace fs = std::filesystem;
    const fs::path src = SPLASHEDIT_SOURCE_DIR;
    fs::remove_all(project);
    fs::create_directories(project);
    fs::copy(src / "tests" / "sprite", project, fs::copy_options::recursive);
    splash::Scene scene = splash::loadScene(project / "sprite.scene");
    for (splash::Object& o : scene.objects)
        if (o.mesh) {
            o.mesh->mesh = (src / "examples" / "courtyard" / "meshes" / "crate.mesh").string();
            for (splash::Material& m : o.mesh->materials)
                m.texture = (src / "examples" / "courtyard" / "textures" / "crate.png").string();
        }
    return scene;
}

std::vector<uint16_t> vramFromFile(const std::filesystem::path& file) {
    std::vector<uint16_t> vram(1024 * 512, 0);
    std::ifstream in(file, std::ios::binary);
    std::vector<uint8_t> d((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    auto u16 = [&](size_t p) { return p + 1 < d.size() ? uint16_t(d[p] | d[p + 1] << 8) : uint16_t(0); };
    if (d.size() < 8 || d[0] != 'V' || d[1] != 'R') return {};
    int na = u16(2), nc = u16(4);
    size_t p = 8;
    for (int i = 0; i < na; i++) {
        int x = u16(p), y = u16(p + 2), w = u16(p + 4), h = u16(p + 6);
        p += 8;
        for (int r = 0; r < h; r++)
            for (int c = 0; c < w; c++, p += 2)
                if (x + c < 1024 && y + r < 512) vram[size_t(y + r) * 1024 + x + c] = u16(p);
        p = (p + 3) & ~size_t(3);
    }
    for (int i = 0; i < nc; i++) {
        int x = u16(p) * 16, y = u16(p + 2), n = u16(p + 4);
        p += 8;
        for (int k = 0; k < n; k++, p += 2)
            if (x + k < 1024 && y < 512) vram[size_t(y) * 1024 + x + k] = u16(p);
        p = (p + 3) & ~size_t(3);
    }
    return vram;
}

splash::UIElement uiBox(const char* name, int x, int y, int w, int h) {
    splash::UIElement e;
    e.type = splash::UIElementType::Box;
    e.name = name;
    e.rect = {x, y, w, h};
    return e;
}

splash::Scene uiScene() {
    splash::Scene s;
    splash::UICanvas hud;
    hud.name = "hud";
    hud.elements.push_back(uiBox("back", 0, 0, 100, 50));
    hud.elements.push_back(uiBox("front", 50, 20, 100, 50));
    splash::UIElement hidden = uiBox("hidden", 0, 0, 200, 200);
    hidden.visible = false;
    hud.elements.push_back(hidden);
    splash::UIElement line;
    line.type = splash::UIElementType::Line;
    line.name = "line";
    line.from = {200, 100};
    line.to = {300, 200};
    hud.elements.push_back(line);
    s.canvases.push_back(hud);
    splash::UICanvas menu;
    menu.name = "menu";
    menu.elements.push_back(uiBox("panel", 10, 10, 20, 20));
    s.canvases.push_back(menu);
    return s;
}

std::vector<uint32_t> gpdPacket(uint8_t type, std::vector<uint32_t> words) {
    std::vector<uint32_t> out = {uint32_t(type) << 24 | uint32_t(words.size())};
    out.insert(out.end(), words.begin(), words.end());
    return out;
}

std::vector<uint8_t> gpdBytes(const std::vector<std::vector<uint32_t>>& packets) {
    const char magic[16] = {'P', 'S', 'X', 'G', 'P', 'U', 'D', 'U', 'M', 'P', 'v', '1', 'r', '1', 0, 0};
    std::vector<uint8_t> b(magic, magic + 16);
    for (const auto& p : packets)
        for (uint32_t w : p)
            for (int i = 0; i < 4; ++i) b.push_back(uint8_t(w >> (8 * i)));
    return b;
}

uint32_t gpdXY(int x, int y) { return uint32_t(y & 0xffff) << 16 | uint32_t(x & 0xffff); }

gpudump::CommandList gpdFrame(const std::vector<uint32_t>& frame, std::vector<uint32_t> state) {
    if (state.empty())
        state = {0xe1000000, 0xe2000000, 0xe3000000, 0xe4000000 | 511u << 10 | 1023u, 0xe5000000, 0xe6000000};
    gpudump::Dump d;
    std::string err;
    const bool ok = gpudump::parse(
        gpdBytes({gpdPacket(1, {0}), gpdPacket(0, state), gpdPacket(5, {}), gpdPacket(0, frame), gpdPacket(2, {0, 0})}),
        d, &err);
    CHECK(ok);
    return gpudump::decode(d);
}

gpuraster::Gpu gpdRender(const std::vector<uint32_t>& frame, std::vector<uint32_t> state, gpuraster::Options options) {
    const gpudump::CommandList list = gpdFrame(frame, std::move(state));
    gpuraster::Gpu gpu;
    gpu.options = options;
    gpuraster::replay(list, list.commands.size(), gpu);
    return gpu;
}

float dist(splash::Vec3 a, splash::Vec3 b) { return splash::magnitude(a - b); }

}  // namespace edtest

using namespace edtest;

// ---- Rooms and portals
namespace roomtest {
namespace fs = std::filesystem;

uint16_t rd16(const std::string& b, size_t at) { return uint16_t(uint8_t(b[at]) | (uint8_t(b[at + 1]) << 8)); }

int16_t rdi16(const std::string& b, size_t at) { return int16_t(rd16(b, at)); }

int32_t rd32(const std::string& b, size_t at) {
    return int32_t(uint32_t(rd16(b, at)) | (uint32_t(rd16(b, at + 2)) << 16));
}

splash::Object meshObject(const char* name, const char* mesh, splash::Vec3 pos, bool walkable) {
    splash::Object o;
    o.name = name;
    o.transform.position = pos;
    splash::MeshComponent mc;
    mc.mesh = mesh;
    mc.materials.push_back({"", {1, 1, 1, 1}, {}});
    o.mesh = mc;
    if (walkable) o.collider = splash::ColliderComponent{splash::ColliderKind::Static, false, {}};
    return o;
}

splash::Object roomObject(const std::string& name, splash::Vec3 pos, splash::Vec3 size) {
    splash::Object o;
    o.name = name;
    o.transform.position = pos;
    o.room = splash::RoomComponent{size, {}, {}};
    return o;
}

splash::Scene twoRooms(const fs::path& project) {
    fs::create_directories(project / "meshes");
    splash::Mesh quad;
    const float h = 2.25f;
    quad.positions = {{-h, 0, -h}, {-h, 0, h}, {h, 0, h}, {h, 0, -h}};
    quad.normals.assign(4, {0, 1, 0});
    quad.submeshes = {{0, 1, 2, 0, 2, 3}};
    splash::saveMesh(quad, project / "meshes/quad.mesh");
    splash::Mesh tri;
    tri.positions = {{-1.5f, 0.5f, 1}, {1.5f, 0.5f, 1}, {0, 0.5f, 2}};
    tri.normals.assign(3, {0, 1, 0});
    tri.submeshes = {{0, 1, 2}};
    splash::saveMesh(tri, project / "meshes/tri.mesh");

    splash::Scene s;
    s.objects.push_back(roomObject("Room A", {-3, 1, 0}, {6, 2, 6}));
    s.objects.push_back(roomObject("Room B", {3, 1, 0}, {6, 2, 6}));
    splash::Object door;
    door.name = "Door";
    door.transform.position = {0, 1, 0};
    door.transform.rotation = {0, -0.70710678f, 0, 0.70710678f};  // forward = -X
    door.portal = splash::PortalComponent{"Room A", "Room B", 2, 2, {}};
    s.objects.push_back(door);
    s.objects.push_back(meshObject("Floor A", "meshes/quad.mesh", {-3, 0, 0}, true));
    s.objects.push_back(meshObject("Floor B", "meshes/quad.mesh", {3, 0, 0}, true));
    s.objects.push_back(meshObject("Straddle", "meshes/tri.mesh", {0, 0, 0}, false));
    s.objects.push_back(meshObject("Outside", "meshes/quad.mesh", {50, 0, 50}, false));
    splash::Object nav;
    nav.name = "Nav";
    nav.transform.position = {-3, 0, 0};
    nav.navigation = splash::NavigationComponent{};
    nav.navigation->agentRadius = 0.3f;
    s.objects.push_back(nav);
    return s;
}

std::string readAll(const fs::path& p) {
    std::ifstream in(p, std::ios::binary);
    return std::string((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
}

bool hasError(const splash::ExportResult& r, const std::string& part) {
    return std::any_of(r.errors.begin(), r.errors.end(),
                       [&](const std::string& e) { return e.find(part) != std::string::npos; });
}

}  // namespace roomtest

namespace disctest {
namespace fs = std::filesystem;

std::vector<uint8_t> bytesOf(const fs::path& p) {
    std::ifstream in(p, std::ios::binary);
    return std::vector<uint8_t>((std::istreambuf_iterator<char>(in)), {});
}

void writeBytes(const fs::path& p, const std::vector<uint8_t>& b) {
    std::ofstream out(p, std::ios::binary | std::ios::trunc);
    out.write(reinterpret_cast<const char*>(b.data()), std::streamsize(b.size()));
}

uint64_t fnv(const uint8_t* p, size_t n) {
    uint64_t h = 1469598103934665603ull;
    for (size_t i = 0; i < n; i++) {
        h ^= p[i];
        h *= 1099511628211ull;
    }
    return h;
}

std::vector<std::vector<uint8_t>> fixtures() {
    const std::vector<uint8_t>& lic = splash::psxsplashLicence();
    std::vector<std::vector<uint8_t>> out;
    for (size_t count : {size_t(12), size_t(16)}) {
        std::vector<uint8_t> a, b, c;
        for (size_t i = 0; i < count; i++) {
            const uint8_t* s = lic.data() + (i < 12 ? i : i - 12) * 2336;
            a.insert(a.end(), s, s + 2336);
            uint8_t head[16] = {0, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0, 0, 2, uint8_t(i), 2};
            b.insert(b.end(), head, head + 16);
            b.insert(b.end(), s, s + 2336);
            c.insert(c.end(), s + 8, s + 8 + 2048);
        }
        out.push_back(a);
        out.push_back(b);
        out.push_back(c);
    }
    return out;
}

bool sameSectors(const std::vector<splash::LicenceSector>& a, const std::vector<splash::LicenceSector>& b) {
    if (a.size() != b.size()) return false;
    for (size_t i = 0; i < a.size(); i++)
        if (std::memcmp(a[i].sub, b[i].sub, 8) != 0 || std::memcmp(a[i].data, b[i].data, sizeof a[i].data) != 0)
            return false;
    return true;
}

std::vector<uint8_t> cdEngine() {
    std::vector<uint8_t> e(2048, 0);
    std::memcpy(e.data(), "PS-X EXE", 8);
    const char* marker = "SCENE%d/SCENE_%d.SPK;1";
    e.insert(e.end(), marker, marker + std::strlen(marker) + 1);
    e.resize(e.size() + 100, 0);
    return e;
}

const uint8_t* rawSector(const std::vector<uint8_t>& bin, uint32_t lba) { return bin.data() + size_t(lba) * 2352; }

}  // namespace disctest

// ---- Unity project import ----

namespace unitytest {
namespace fs = std::filesystem;

std::vector<std::string> names(const std::vector<splash::Object>& objs) {
    std::vector<std::string> out;
    for (const splash::Object& o : objs) out.push_back(o.name);
    return out;
}

const splash::Object* findObj(const std::vector<splash::Object>& objs, const std::string& name) {
    for (const splash::Object& o : objs)
        if (o.name == name) return &o;
    return nullptr;
}

bool hasItem(const splash::unity::ImportReport& r, splash::unity::ReportItem::Kind k, const std::string& object,
             const std::string& part) {
    for (const auto& it : r.items)
        if (it.kind == k && it.object == object && it.what.find(part) != std::string::npos) return true;
    return false;
}

splash::Scene mini(splash::unity::ImportReport& r, const char* out) {
    const fs::path dest = g_outDir / out;
    fs::remove_all(dest);
    fs::create_directories(dest);
    const splash::unity::GuidIndex idx = splash::unity::indexGuids(kMini);
    return splash::unity::convertScene(kMini, idx, kMini / "Assets" / "Scenes" / "Mini.unity", dest, r);
}

}  // namespace unitytest
