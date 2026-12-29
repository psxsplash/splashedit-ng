#include "test_helpers.hh"

using namespace edtest;

namespace fs = std::filesystem;

// Player controls in the pack (splashpack v33): turn speed, sprint mode and the
// stick threshold are 4 bytes at 172, written only when one is not the engine
// default, so a scene with the defaults packs exactly as before.
static void testPlayerControlsHeader() {
    using roomtest::rd16;
    const fs::path project = fs::path(SPLASHEDIT_SOURCE_DIR) / "templates" / "first-person";
    const fs::path dir = g_outDir / "player_controls";
    fs::remove_all(dir);
    fs::create_directories(dir);
    const splash::Scene base = splash::loadScene(project / "first_person.scene");
    auto pack = [&](const char* name, const std::function<void(splash::Scene&)>& edit) {
        splash::Scene sc = base;
        edit(sc);
        const fs::path out = dir / name;
        splash::ExportResult r = splash::exportSplashpack(sc, project, out);
        CHECK(r.ok());
        for (const std::string& e : r.errors) std::fprintf(stderr, "  %s\n", e.c_str());
        return fileBytes(out);
    };
    auto player = [](splash::Scene& sc) -> splash::PlayerComponent* {
        for (splash::Object& o : sc.objects)
            if (o.player) return &*o.player;
        return nullptr;
    };
    auto headerSize = [](unsigned v) {
        return v >= 33 ? 176 : v >= 32 ? 172 : v >= 30 ? 168 : v >= 29 ? 164 : v >= 28 ? 160 : 156;
    };
    CHECK(player(const_cast<splash::Scene&>(base)) != nullptr);

    // Defaults: not v33, and the settings read back as the defaults.
    const std::string def = pack("default.splashpack", [](splash::Scene&) {});
    CHECK(def.size() > 176);
    if (def.size() <= 176) return;
    const unsigned defVersion = rd16(def, 2);
    CHECK(defVersion >= 27 && defVersion < 33);
    {
        splash::Scene sc = base;
        CHECK(player(sc) && player(sc)->turnSpeed == 105.46875f && !player(sc)->sprintToggle &&
              player(sc)->stickThreshold == 0.5f);
    }

    // Turn speed 210.9375 deg/s: 210.9375 / 180 * 4096 / 30 = 160.
    const std::string turn = pack("turn.splashpack", [&](splash::Scene& sc) { player(sc)->turnSpeed = 210.9375f; });
    CHECK(turn.size() > 176 && rd16(turn, 2) == 33);
    CHECK(turn.size() == def.size() + size_t(176 - headerSize(defVersion)));
    CHECK(turn.size() > 176 && rd16(turn, 172) == 160 && uint8_t(turn[174]) == 0 && uint8_t(turn[175]) == 64);

    const std::string tog = pack("toggle.splashpack", [&](splash::Scene& sc) { player(sc)->sprintToggle = true; });
    CHECK(tog.size() > 176 && rd16(tog, 2) == 33 && uint8_t(tog[174]) == 1);
    CHECK(tog.size() > 176 && rd16(tog, 172) == 80 && uint8_t(tog[175]) == 64);

    const std::string stick = pack("stick.splashpack", [&](splash::Scene& sc) { player(sc)->stickThreshold = 0.25f; });
    CHECK(stick.size() > 176 && rd16(stick, 2) == 33 && uint8_t(stick[175]) == 32);  // round(0.25 * 127)
    CHECK(stick.size() > 176 && rd16(stick, 172) == 80 && uint8_t(stick[174]) == 0);
}

TEST(PlayerControls, testPlayerControlsHeader) { testPlayerControlsHeader(); }
