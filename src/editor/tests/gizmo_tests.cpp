#include "test_helpers.hh"

using namespace edtest;

namespace {

bool sameQuat(splash::Quat a, splash::Quat b) { return a.x == b.x && a.y == b.y && a.z == b.z && a.w == b.w; }

// The pure maths behind the rotate and scale gizmos.
void testGizmoMath() {
    const float pi = editor::kPi;
    auto nearF = [](float a, float b) { return std::fabs(a - b) < 1e-4f; };
    // Quaternion.AngleAxis(90, up) * forward == right, as in Unity.
    splash::Quat q = editor::quatAxisAngle({0, 1, 0}, pi / 2);
    CHECK(nearV(splash::rotate(q, {0, 0, 1}), {1, 0, 0}));
    // The axis need not be unit length; a zero axis is the identity.
    CHECK(nearV(splash::rotate(editor::quatAxisAngle({0, 0, 5}, pi / 2), {1, 0, 0}), {0, 1, 0}));
    CHECK(sameQuat(editor::quatAxisAngle({0, 0, 0}, 1), splash::Quat{}));
    // a * b applies b first: 90 about Y then 90 about X takes +Z to +X then keeps it.
    splash::Quat x90 = editor::quatAxisAngle({1, 0, 0}, pi / 2);
    CHECK(nearV(splash::rotate(editor::quatMul(x90, q), {0, 0, 1}), {1, 0, 0}));
    CHECK(nearV(splash::rotate(editor::quatMul(q, x90), {0, 1, 0}), {1, 0, 0}));
    splash::Quat n = editor::quatNormalize({0, 0, 0, 2});
    CHECK(sameQuat(n, splash::Quat{}));
    CHECK(sameQuat(editor::quatNormalize({0, 0, 0, 0}), splash::Quat{}));

    // Mouse angle around the centre, y down: right is 0, below is +90.
    CHECK(nearF(editor::screenAngle(100, 100, 150, 100), 0));
    CHECK(nearF(editor::screenAngle(100, 100, 100, 160), pi / 2));
    // Steps go the short way across the +-180 seam, so a drag can pass it.
    CHECK(nearF(editor::angleStep(pi - 0.1f, -pi + 0.1f), 0.2f));
    CHECK(nearF(editor::angleStep(-pi + 0.1f, pi - 0.1f), -0.2f));
    CHECK(nearF(editor::angleStep(0.5f, 0.2f), -0.3f));
    float acc = 0, last = 0;
    for (int i = 1; i <= 40; ++i) {  // a full turn and a bit, in 10 degree steps
        float a = std::remainder(i * pi / 18, 2 * pi);
        acc += editor::angleStep(last, a);
        last = a;
    }
    CHECK(nearF(acc, 40 * pi / 18));

    // Snapping.
    CHECK(editor::snapTo(0.37f, 0.25f) == 0.25f);
    CHECK(editor::snapTo(0.38f, 0.25f) == 0.5f);
    CHECK(editor::snapTo(0.37f, 0) == 0.37f);
    CHECK(nearF(editor::rotateDragDegrees(pi / 4, 0), 45));
    CHECK(editor::rotateDragDegrees(23.0f * pi / 180, 15) == 30);
    CHECK(editor::rotateDragDegrees(-22.0f * pi / 180, 15) == -15);
    CHECK(editor::rotateDragDegrees(7.0f * pi / 180, 15) == 0);
    CHECK(nearF(editor::scaleAxis(1, 1.234f, 0.1f), 1.2f));
    CHECK(nearF(editor::scaleAxis(1, 1.234f, 0), 1.234f));
    CHECK(nearF(editor::scaleAxis(2, 0.5f, 0), 1));
    CHECK(editor::rotateDragDegrees(23.0f * pi / 180, 22.5f) == 22.5f);
    CHECK(nearF(editor::scaleAxis(1, 1.234f, 0.25f), 1.25f));
    CHECK(editor::clampSnapSteps({NAN, 0, 0.5f}) == (editor::SnapSteps{0.25f, 0.1f, 0.5f}));
}

// #356: the Player view's field of view from the engine's projection H.
// H is authored for 320x240, so the horizontal FOV is 2 * atan(160 / H).
void testPlayerViewFov() {
    auto nearF = [](float a, float b, float eps = 0.01f) { return std::fabs(a - b) < eps; };
    CHECK(editor::kDefaultProjectionH == 120);  // psxsplash camera.hh m_projH
    CHECK(nearF(editor::horizontalFovDegrees(120), 106.26f));
    CHECK(nearF(editor::horizontalFovDegrees(120, 320), 106.26f));
    CHECK(nearF(editor::verticalFovDegrees(120), 90.0f));
    CHECK(nearF(editor::horizontalFovDegrees(160), 90.0f));  // H = half width: 90 degrees across
    CHECK(nearF(editor::horizontalFovDegrees(240), 67.38f));
    CHECK(editor::horizontalFovDegrees(60) > editor::horizontalFovDegrees(120));  // smaller H, wider view
    CHECK(editor::projectionHLabel(120) == "H 120  \xc2\xb7  106.3\xc2\xb0");
    CHECK(editor::projectionHLabel(240) == "H 240  \xc2\xb7  67.4\xc2\xb0");
    // The slider round-trips and clamps to its span.
    CHECK(editor::sliderToProjectionH(editor::projectionHToSlider(120)) == 120);
    CHECK(editor::sliderToProjectionH(0) == editor::kSliderMinH &&
          editor::sliderToProjectionH(1) == editor::kSliderMaxH);
    CHECK(editor::sliderToProjectionH(-3) == editor::kSliderMinH && editor::projectionHToSlider(5000) == 1.f);
    // A 4:3 panel shows the game's frame exactly; the view's vertical FOV is
    // the engine's (90 degrees at H 120).
    editor::PlayerFrame f = editor::playerFrame(120, 4.f / 3.f);
    CHECK(nearF(f.fovY * 180 / editor::kPi, 90.f) && nearF(f.fracW, 1) && nearF(f.fracH, 1));
    // Wider: the same vertical FOV, the frame a centred part of the width.
    f = editor::playerFrame(120, 16.f / 9.f);
    CHECK(nearF(f.fovY * 180 / editor::kPi, 90.f) && nearF(f.fracH, 1) && nearF(f.fracW, 0.75f));
    // Taller: widened until the game's whole width fits.
    f = editor::playerFrame(120, 1.f);
    CHECK(nearF(std::tan(f.fovY / 2), 160.f / 120.f, 1e-4f) && nearF(f.fracW, 1) && nearF(f.fracH, 0.75f));
}

// splashedit-ng#555: the wheel enlarges the finished picture about the
// pointer, the picture always covering the panel.
void testPictureZoom() {
    auto nearF = [](float a, float b) { return std::fabs(a - b) < 1e-4f; };
    editor::PictureZoom z;
    CHECK(!z.zoomed());
    z.drag(0.3f, -0.3f);  // nothing to move at 100%
    CHECK(z.x == 0 && z.y == 0);
    z.wheel(0.75f, 0.25f, 4);
    CHECK(z.zoomed() && nearF(z.zoom, std::pow(editor::PictureZoom::kStep, 4.f)));
    // The part under the pointer is still under it.
    CHECK(nearF((0.75f - z.x) / z.zoom, 0.75f) && nearF((0.25f - z.y) / z.zoom, 0.25f));
    z.drag(10, 10);
    CHECK(z.x == 0 && z.y == 0);
    z.drag(-10, -10);
    CHECK(nearF(z.x, 1 - z.zoom) && nearF(z.y, 1 - z.zoom));
    z.wheel(0.5f, 0.5f, 100);
    CHECK(z.zoom == editor::PictureZoom::kMax);
    // Notches back out end at exactly 100% and the panel.
    z = {};
    z.wheel(0.9f, 0.9f, 3);
    for (int i = 0; i < 3; i++) z.wheel(0.1f, 0.2f, -1);
    CHECK(z.zoom == 1 && z.x == 0 && z.y == 0);
}

// #356: the Player view looks from the player's position raised by its
// height, along its yaw; #355: lights with a direction and the player get an
// arrow, bright when selected.
void testPlayerViewCamera() {
    auto nearF = [](float a, float b) { return std::fabs(a - b) < 1e-3f; };
    splash::Scene sc;
    splash::Object ground;
    ground.name = "Ground";
    splash::Object player;
    player.name = "Player";
    player.player = splash::PlayerComponent{};
    player.player->playerHeight = 1.5f;
    player.transform.position = {2, 1, -3};
    player.transform.rotation = editor::quatEuler({0, 90, 0});
    splash::Object off = player;  // an inactive player first: the export skips it
    off.name = "Off";
    off.active = false;
    off.transform.position = {50, 0, 50};
    splash::Object sun;
    sun.name = "Sun";
    sun.light = splash::LightComponent{};
    sun.light->kind = splash::LightKind::Directional;
    sun.transform.rotation = editor::quatEuler({90, 0, 0});  // pointing straight down
    splash::Object spot = sun;
    spot.name = "Spot";
    spot.light->kind = splash::LightKind::Spot;
    spot.transform.rotation = editor::quatEuler({0, 0, 0});
    splash::Object lamp = sun;
    lamp.name = "Lamp";
    lamp.light->kind = splash::LightKind::Point;
    sc.objects = {ground, off, player, sun, spot, lamp};
    const std::vector<splash::FlatObject> flats = splash::flatten(sc);
    const splash::FlatObject* pl = editor::scenePlayer(flats);
    CHECK(pl && pl->object->name == "Player");
    if (pl) {
        const editor::PlayerEye e = editor::playerEye(*pl);
        CHECK(nearV(e.eye, {2, 2.5f, -3}, 1e-4f));  // position + eye height
        CHECK(nearF(e.yawDegrees, 90));
        CHECK(nearV(e.forward, {1, 0, 0}, 1e-4f));  // yaw 90 faces +X, as Unity's forward
        // Pitch and roll do not tilt the start camera's look on the plane.
        splash::FlatObject tilted = *pl;
        tilted.worldRotation = editor::quatEuler({30, 180, 0});
        CHECK(nearV(editor::playerEye(tilted).forward, {0, 0, -1}, 1e-4f));
        CHECK(editor::markerArrow(*pl).has_value() && nearV(*editor::markerArrow(*pl), {1, 0, 0}, 1e-4f));
    }
    CHECK(!editor::scenePlayer(splash::flatten(splash::Scene{})));
    // Directional and spot lights point along +Z of their rotation; point lights have no arrow.
    auto arrowOf = [&](const char* name) -> std::optional<splash::Vec3> {
        for (const splash::FlatObject& fo : flats)
            if (fo.object->name == name) return editor::markerArrow(fo);
        return std::nullopt;
    };
    CHECK(arrowOf("Sun") && nearV(*arrowOf("Sun"), {0, -1, 0}, 1e-4f));
    CHECK(arrowOf("Spot") && nearV(*arrowOf("Spot"), {0, 0, 1}, 1e-4f));
    CHECK(!arrowOf("Lamp"));
    CHECK(!arrowOf("Ground"));
    // Bright when selected, dimmed otherwise.
    CHECK(editor::markerArrowAlpha(true) == editor::kArrowBright && editor::kArrowBright == 255);
    CHECK(editor::markerArrowAlpha(false) == editor::kArrowDim && editor::kArrowDim < editor::kArrowBright / 2);
}

// #355 follow-up: light markers tinted with the light's colour (dark ones
// lifted so they still read), the player drawn as a stick figure as tall as
// its player height, standing at its position and facing its yaw.
void testPlayerMarkers() {
    using T = std::array<uint8_t, 3>;
    CHECK((editor::lightMarkerTint({1, 1, 1}) == T{255, 255, 255}));
    CHECK((editor::lightMarkerTint({1, 0.5f, 0}) == T{255, 128, 0}));
    CHECK((editor::lightMarkerTint({0.2f, 0.4f, 1}) == T{51, 102, 255}));
    CHECK((editor::lightMarkerTint({0, 0, 0}) == T{102, 102, 102}));     // black: grey at the floor
    CHECK((editor::lightMarkerTint({0.1f, 0, 0.2f}) == T{51, 0, 102}));  // dark: hue kept, lifted
    CHECK((editor::lightMarkerTint({4, -1, 0.5f}) == T{255, 0, 128}));   // out of range: clamped

    auto figureOf = [](float height, splash::Vec3 pos, float yaw) {
        splash::Scene sc;
        splash::Object o;
        o.name = "Player";
        o.player = splash::PlayerComponent{};
        o.player->playerHeight = height;
        o.transform.position = pos;
        o.transform.rotation = editor::quatEuler({0, yaw, 0});
        sc.objects = {o};
        const std::vector<splash::FlatObject> flats = splash::flatten(sc);
        return editor::playerStickFigure(flats[0]);
    };
    for (float height : {1.8f, 1.2f, 3.0f}) {
        const splash::Vec3 pos{2, 1, -3};
        const editor::StickFigure fig = figureOf(height, pos, 0);
        CHECK(fig.lines.size() == 5);
        float lo = 1e9f, hi = -1e9f;
        for (const auto& [a, b] : fig.lines) {
            lo = std::min({lo, a.y, b.y});
            hi = std::max({hi, a.y, b.y});
        }
        hi = std::max(hi, fig.head.y + fig.headRadius);
        CHECK(std::fabs(lo - pos.y) < 1e-4f);             // feet on its position
        CHECK(std::fabs(hi - (pos.y + height)) < 1e-4f);  // top of the head at the player height
        CHECK(std::fabs(fig.head.x - pos.x) < 1e-4f && std::fabs(fig.head.z - pos.z) < 1e-4f);
    }
    // Facing its yaw: at yaw 0 the feet spread along X, at yaw 90 along Z.
    auto feetSpread = [](const editor::StickFigure& fig) { return fig.lines[4].second - fig.lines[3].second; };
    const splash::Vec3 s0 = feetSpread(figureOf(1.8f, {0, 0, 0}, 0)), s90 = feetSpread(figureOf(1.8f, {0, 0, 0}, 90));
    CHECK(std::fabs(s0.x) > 0.3f && std::fabs(s0.z) < 1e-4f);
    CHECK(std::fabs(s90.z) > 0.3f && std::fabs(s90.x) < 1e-4f);
}

// #356: the Player view's H is kept per project in the editor's preferences.
void testPlayerViewHStore() {
    namespace fs = std::filesystem;
    const fs::path dir = fs::temp_directory_path() / ("splashedit-pvh-" + std::to_string(std::rand()));
    fs::create_directories(dir);
    const fs::path file = dir / "player-view.cfg";
    const fs::path a = dir / "projA", b = dir / "projB";
    CHECK(editor::loadProjectionH(file, a) == 0);  // no file yet: the scene's H
    CHECK(editor::saveProjectionH(file, a, 200));
    CHECK(editor::saveProjectionH(file, b, 64));
    CHECK(editor::loadProjectionH(file, a) == 200 && editor::loadProjectionH(file, b) == 64);
    CHECK(editor::loadProjectionH(file, a / "") == 200);  // a trailing separator is the same project
    CHECK(editor::saveProjectionH(file, a, 5000));        // clamped to Camera.SetH's 1..1024
    CHECK(editor::loadProjectionH(file, a) == 1024 && editor::loadProjectionH(file, b) == 64);
    CHECK(editor::loadProjectionH(file, dir / "projC") == 0);
    // 0 drops the try-out, and the 120 an earlier reset saved is none either.
    CHECK(editor::saveProjectionH(file, b, 0));
    CHECK(editor::loadProjectionH(file, b) == 0 && editor::loadProjectionH(file, a) == 1024);
    CHECK(editor::saveProjectionH(file, b, 120));
    CHECK(editor::loadProjectionH(file, b) == 0);
    CHECK(!editor::saveProjectionH(dir / "missing" / "x.cfg", a, 100));
    std::error_code ec;
    fs::remove_all(dir, ec);
}

// A scale gizmo can never reach zero or flip an object.
void testScaleClamp() {
    using editor::kMinScale;
    // Dragged through zero and beyond: held at the minimum, still positive.
    CHECK(editor::scaleAxis(1, 0, 0) == kMinScale);
    CHECK(editor::scaleAxis(1, -3, 0) == kMinScale);
    CHECK(editor::scaleAxis(1, 0.001f, 0) == kMinScale);
    // Snapping a tiny value to 0 does not reach zero either.
    CHECK(editor::scaleAxis(1, 0.04f, 0.1f) == kMinScale);
    CHECK(editor::scaleAxis(0.5f, 0.05f, 0.1f) == kMinScale);
    // Above the minimum it is left alone.
    CHECK(editor::scaleAxis(1, 0.02f, 0) == 0.02f);
    // An object already mirrored stays mirrored and away from zero.
    CHECK(editor::scaleAxis(-2, 0.5f, 0) == -1);
    CHECK(editor::scaleAxis(-2, -1, 0) == -kMinScale);
    CHECK(editor::scaleAxis(-2, 0, 0) == -kMinScale);
    // A zero start recovers to the minimum rather than staying collapsed.
    CHECK(editor::scaleAxis(0, 3, 0) == kMinScale);
    CHECK(editor::clampScale(std::nanf(""), 1) == kMinScale);
    // Uniform: per component, each keeping its sign; snap scales the factor.
    splash::Vec3 u = editor::scaleUniform({1, 2, -0.5f}, -1, 0);
    CHECK(u.x == kMinScale && u.y == kMinScale && u.z == -kMinScale);
    u = editor::scaleUniform({1, 2, 0.5f}, 1.13f, 0.1f);
    CHECK(nearV(u, {1.1f, 2.2f, 0.55f}));
}

// A plane handle scales its two axes as the centre handle scales all three
// and leaves the third exactly alone (#264).
void testScalePlane() {
    using editor::kMinScale;
    splash::Vec3 p = editor::scalePlane({1, 2, 3}, 0, 1, 1.5f, 0);
    CHECK(nearV(p, {1.5f, 3, 3}) && p.z == 3);
    p = editor::scalePlane({1, 2, 3}, 1, 2, 2, 0);
    CHECK(p.x == 1 && nearV(p, {1, 4, 6}));
    p = editor::scalePlane({1, 2, 3}, 0, 2, 0.5f, 0);
    CHECK(p.y == 2 && nearV(p, {0.5f, 2, 1.5f}));
    // Snapping rounds the factor, so the plane's proportions survive.
    p = editor::scalePlane({1, 2, 0.5f}, 0, 1, 1.13f, 0.1f);
    CHECK(nearV(p, {1.1f, 2.2f, 0.5f}));
    // Clamped per component like the other handles; mirrored stays mirrored.
    p = editor::scalePlane({-1, 2, 5}, 0, 1, -1, 0);
    CHECK(p.x == -kMinScale && p.y == kMinScale && p.z == 5);
}

// The inspector's locked Scale field: one axis edited, all three times the
// same factor, from the scale the edit began with (#264).
void testLockedScale() {
    CHECK(editor::lockedScale({1, 1, 1}, 0, 2) == (splash::Vec3{2, 2, 2}));
    CHECK(editor::lockedScale({1, 2, 1}, 0, 2) == (splash::Vec3{2, 4, 2}));
    CHECK(editor::lockedScale({1, 2, 1}, 1, 1) == (splash::Vec3{0.5f, 1, 0.5f}));
    CHECK(nearV(editor::lockedScale({1, 2, 4}, 2, 1), {0.25f, 0.5f, 1}));
    // The edited axis takes the value exactly, even where value / start rounds.
    CHECK(editor::lockedScale({3, 7, 11}, 0, 1).x == 1);
    CHECK(editor::lockedScale({0.3f, 0.7f, 1.1f}, 1, 0.9f).y == 0.9f);
    // Negative: the factor keeps its sign, so the proportions (and the
    // mirroring) of the start are kept: -1 to 2 is a factor of -2.
    CHECK(editor::lockedScale({-1, 2, 1}, 0, 2) == (splash::Vec3{2, -4, -2}));
    CHECK(editor::lockedScale({-1, 2, 1}, 0, -3) == (splash::Vec3{-3, 6, 3}));
    // Zero typed: every axis to zero (not clamped; the field allows it).
    CHECK(editor::lockedScale({1, 2, 1}, 0, 0) == (splash::Vec3{0, 0, 0}));
    // A zero start axis has no ratio: that axis alone, unless all are zero.
    CHECK(editor::lockedScale({0, 2, 1}, 0, 3) == (splash::Vec3{3, 2, 1}));
    CHECK(editor::lockedScale({0, 0, 0}, 1, 2) == (splash::Vec3{2, 2, 2}));
    // A scrub: each frame from the same start, so passing through zero
    // and back keeps the proportions.
    const splash::Vec3 start{1, 2, 3};
    splash::Vec3 s = editor::lockedScale(start, 0, 0);
    s = editor::lockedScale(start, 0, -0.5f);
    s = editor::lockedScale(start, 0, 2);
    CHECK(s == (splash::Vec3{2, 4, 6}));
}

// The Scale lock's icon (#264 feedback): one chain in two states, whole
// while the proportions are kept, broken while the axes are free.
void testScaleLockIcon() {
    CHECK(std::strcmp(icon::scaleLock(true), icon::scaleLock(false)) != 0);
    CHECK(std::strcmp(icon::scaleLock(true), icon::link) == 0);
    CHECK(std::strcmp(icon::scaleLock(false), icon::unlink) == 0);
}

// One gizmo drag (many merged edits) undoes to the exact transform before it
// and redoes to the exact transform after it, for rotate and for scale.
void testGizmoUndo() {
    editor::Document d;
    splash::Scene s = sample();
    s.objects[0].transform.rotation = editor::quatAxisAngle({0.3f, 1, 0.2f}, 0.7f);
    s.objects[0].transform.scale = {1.5f, 0.75f, 2};
    d.reset(s);
    const splash::Transform before = d.object({0})->transform;

    // A rotate drag: a run of frames about world Y, as the gizmo edits.
    splash::Quat last;
    for (int f = 1; f <= 8; ++f) {
        float deg = editor::rotateDragDegrees(f * 0.05f, 15);
        last = editor::quatNormalize(
            editor::quatMul(editor::quatAxisAngle({0, 1, 0}, deg * editor::kPi / 180), before.rotation));
        d.edit({0}, [&](splash::Object& o) { o.transform.rotation = last; }, "gizmo.rotate");
    }
    d.endMerge();
    CHECK(d.historySize() == 1);
    CHECK(sameQuat(d.object({0})->transform.rotation, last));
    CHECK(!sameQuat(last, before.rotation));
    CHECK(d.undo());
    CHECK(sameQuat(d.object({0})->transform.rotation, before.rotation));
    CHECK(d.object({0})->transform.scale == before.scale && d.object({0})->transform.position == before.position);
    CHECK(d.redo());
    CHECK(sameQuat(d.object({0})->transform.rotation, last));

    // A scale drag on X, then a uniform one: two drags, two steps.
    const splash::Transform mid = d.object({0})->transform;
    splash::Vec3 sx = mid.scale;
    for (int f = 1; f <= 6; ++f) {
        sx.x = editor::scaleAxis(mid.scale.x, 1 + f * 0.1f, 0);
        d.edit({0}, [&](splash::Object& o) { o.transform.scale = sx; }, "gizmo.scale");
    }
    d.endMerge();
    splash::Vec3 su;
    for (int f = 1; f <= 6; ++f) {
        su = editor::scaleUniform(sx, 1 - f * 0.3f, 0);  // past zero: clamped
        d.edit({0}, [&](splash::Object& o) { o.transform.scale = su; }, "gizmo.scale");
    }
    d.endMerge();
    CHECK(d.historySize() == 3);
    CHECK(su.x == editor::kMinScale && su.y == editor::kMinScale && su.z == editor::kMinScale);
    CHECK(d.object({0})->transform.scale == su);
    CHECK(d.undo());
    CHECK(d.object({0})->transform.scale == sx);
    CHECK(d.undo());
    CHECK(d.object({0})->transform.scale == mid.scale);
    CHECK(sameQuat(d.object({0})->transform.rotation, last));
    CHECK(d.undo());
    CHECK(sameQuat(d.object({0})->transform.rotation, before.rotation));
    CHECK(d.object({0})->transform.scale == before.scale);
    CHECK(!d.dirty());
    CHECK(d.redo() && d.redo());
    CHECK(d.object({0})->transform.scale == sx);
    CHECK(d.redo());
    CHECK(d.object({0})->transform.scale == su);

    // A rotate drag right after a move drag does not merge into it.
    d.reset(sample());
    setX(d, {0}, 5, "gizmo.move");
    d.edit({0}, [&](splash::Object& o) { o.transform.rotation = last; }, "gizmo.rotate");
    CHECK(d.historySize() == 2);
}

}  // namespace

TEST(Gizmo, testGizmoMath) { testGizmoMath(); }
TEST(Gizmo, testPlayerViewFov) { testPlayerViewFov(); }
TEST(Gizmo, testPlayerViewCamera) { testPlayerViewCamera(); }
TEST(Gizmo, testPictureZoom) { testPictureZoom(); }
TEST(Gizmo, testPlayerViewHStore) { testPlayerViewHStore(); }
TEST(Gizmo, testPlayerMarkers) { testPlayerMarkers(); }
TEST(Gizmo, testScaleClamp) { testScaleClamp(); }
TEST(Gizmo, testScalePlane) { testScalePlane(); }
TEST(Gizmo, testLockedScale) { testLockedScale(); }
TEST(Gizmo, testScaleLockIcon) { testScaleLockIcon(); }
TEST(Gizmo, testGizmoUndo) { testGizmoUndo(); }
