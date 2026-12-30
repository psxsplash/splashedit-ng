#include "test_helpers.hh"

using namespace edtest;

void testRoomsErrors() {
    using namespace roomtest;
    const fs::path project = g_outDir / "rooms-errors";
    fs::remove_all(project);
    const splash::Scene base = twoRooms(project);
    const fs::path out = project / "scene.splashpack";

    // 31 rooms export; 32 do not (psxsplash's visited mask covers rooms < 32).
    splash::Scene many = base;
    for (int i = 0; i < 29; i++)
        many.objects.push_back(roomObject("Extra " + std::to_string(i), {float(10 + 2 * i), 1, -20}, {1, 1, 1}));
    splash::ExportResult ok31 = splash::exportSplashpack(many, project, out);
    CHECK(ok31.ok() && ok31.stats.rooms.size() == 31);
    many.objects.push_back(roomObject("Extra 29", {80, 1, -20}, {1, 1, 1}));
    splash::ExportResult bad32 = splash::exportSplashpack(many, project, out);
    CHECK(!bad32.ok() && hasError(bad32, "32 Rooms, at most 31"));

    // A portal naming a room that does not exist, or the same room twice.
    splash::Scene missing = base;
    for (splash::Object& o : missing.objects)
        if (o.portal) o.portal->roomB = "Room C";
    splash::ExportResult noRoom = splash::exportSplashpack(missing, project, out);
    CHECK(!noRoom.ok() && hasError(noRoom, "portal Door") && hasError(noRoom, "'Room C'"));
    for (splash::Object& o : missing.objects)
        if (o.portal) o.portal->roomB = "Room A";
    splash::ExportResult same = splash::exportSplashpack(missing, project, out);
    CHECK(!same.ok() && hasError(same, "portal Door: room A and room B are the same"));

    // Rooms and world streaming together.
    splash::Scene streaming = base;
    streaming.settings.streamWorld = true;
    splash::ExportResult st = splash::exportSplashpack(streaming, project, out);
    CHECK(!st.ok() && hasError(st, "Rooms and world streaming"));
}

// Room and Portal components survive save and load, unknown keys included.
// The editor's side of rooms: the pickers add and remove both kinds, a
// portal's room edit is one undo step, the inspector's warnings are the
// exporter's, and the viewport arrow's frame points from room A into room B.
void testRoomsEditor() {
    using namespace roomtest;
    using editor::ComponentKind;
    splash::Object o;
    o.name = "Hall";
    CHECK(editor::cannotAdd(o, ComponentKind::Room).empty() && editor::cannotAdd(o, ComponentKind::Portal).empty());
    CHECK(editor::addComponent(o, ComponentKind::Room) && o.room && o.room->size.x == 1 && o.room->offset.y == 0);
    CHECK(editor::addComponent(o, ComponentKind::Portal) && o.portal && o.portal->width == 2 && o.portal->height == 3 &&
          o.portal->roomA.empty());
    CHECK(editor::cannotAdd(o, ComponentKind::Room) == "Already added" &&
          !editor::addComponent(o, ComponentKind::Portal));
    CHECK(editor::removeComponent(o, ComponentKind::Room) && !o.room && o.portal);
    CHECK(editor::removeComponent(o, ComponentKind::Portal) && !o.portal &&
          !editor::removeComponent(o, ComponentKind::Portal));
    std::vector<std::pair<const char*, const char*>> items;
    for (const editor::ObjectPreset& p : editor::presets()) items.push_back({p.label, p.keywords});
    CHECK(std::string(editor::presets()[size_t(editor::rank("portal", items)[0])].label) == "Portal");
    CHECK(std::string(editor::presets()[size_t(editor::rank("room", items)[0])].label) == "Room");
    CHECK(std::string(editor::info(ComponentKind::Portal).label) == "Portal");

    const splash::Scene scene = twoRooms(g_outDir / "rooms-editor");
    editor::Document d;
    d.reset(scene);
    CHECK(d.edit({2}, [](splash::Object& ob) { ob.portal->roomB = ""; }));
    CHECK(d.edit({2}, [](splash::Object& ob) { ob.portal->roomA = "Room B"; }));
    CHECK(d.object({2})->portal->roomA == "Room B" && d.object({2})->portal->roomB.empty());
    CHECK(d.undo() && d.object({2})->portal->roomA == "Room A" && d.object({2})->portal->roomB.empty());
    CHECK(d.undo() && d.object({2})->portal->roomB == "Room B");

    auto problems = [](const splash::Scene& sc) {
        const std::vector<splash::FlatObject> flat = splash::flatten(sc);
        std::vector<const splash::FlatObject*> rooms;
        for (const splash::FlatObject& fo : flat)
            if (fo.object->room) rooms.push_back(&fo);
        return splash::portalProblems(rooms, flat[2]);
    };
    CHECK(problems(scene).empty());
    splash::Scene unset = scene;
    unset.objects[2].portal->roomB.clear();
    CHECK(problems(unset) == std::vector<std::string>{"portal Door room B: not set, pick a Room object"});
    unset.objects[2].portal->roomB = "Room A";
    CHECK(problems(unset) == std::vector<std::string>{"portal Door: room A and room B are the same Room 'Room A'"});

    // The door faces -X; A is at -3 and B at +3, so the frame turns to +X.
    const std::vector<splash::FlatObject> flat = splash::flatten(scene);
    splash::PortalFrame ab = splash::portalFrameAtoB(flat[2], flat[0], flat[1]);
    splash::PortalFrame ba = splash::portalFrameAtoB(flat[2], flat[1], flat[0]);
    CHECK(splash::portalWorldFrame(flat[2]).normal.x < -0.99f);
    CHECK(ab.normal.x > 0.99f && ba.normal.x < -0.99f && ab.right.z == -ba.right.z);
    CHECK(std::fabs(ab.halfW - 1) < 1e-5f && std::fabs(ab.halfH - 1) < 1e-5f);
}

// Renaming a Room carries the portals naming it, on either side and at any
// depth, as one undo step; a second Room still holding the old name keeps
// them where they are, and renaming a non-room touches none.
void testRoomRename() {
    using namespace roomtest;
    splash::Scene scene = twoRooms(g_outDir / "rooms-rename");
    splash::Object back;
    back.name = "Back door";
    back.portal = splash::PortalComponent{"Room B", "Room A", 2, 2, {}};
    scene.objects[1].children.push_back(back);  // {1, 0}: Room A on its B side
    auto a = [](const editor::Document& d, const editor::ObjectPath& p) { return d.object(p)->portal->roomA; };
    auto b = [](const editor::Document& d, const editor::ObjectPath& p) { return d.object(p)->portal->roomB; };

    editor::Document d;
    d.reset(scene);
    CHECK(d.renameObject({0}, "Hall") == 2);
    CHECK(d.object({0})->name == "Hall" && a(d, {2}) == "Hall" && b(d, {2}) == "Room B");
    CHECK(a(d, {1, 0}) == "Room B" && b(d, {1, 0}) == "Hall");
    CHECK(d.undo() && d.object({0})->name == "Room A" && a(d, {2}) == "Room A" && b(d, {1, 0}) == "Room A");
    CHECK(d.redo() && d.object({0})->name == "Hall" && a(d, {2}) == "Hall" && b(d, {1, 0}) == "Hall");
    CHECK(d.undo());
    CHECK(d.renameObject({1}, "Kitchen") == 2 && b(d, {2}) == "Kitchen" && a(d, {1, 0}) == "Kitchen");
    CHECK(d.undo());

    CHECK(d.renameObject({0}, "Room A") == -1 && d.renameObject({0}, "") == -1 && d.renameObject({99}, "X") == -1);
    CHECK(!d.canUndo());

    // A second Room named "Room A": the portals still resolve to it.
    splash::Scene twin = scene;
    twin.objects.push_back(roomObject("Room A", {0, 1, 9}, {2, 2, 2}));
    editor::Document t;
    t.reset(twin);
    CHECK(t.renameObject({0}, "Hall") == 0);
    CHECK(t.object({0})->name == "Hall" && a(t, {2}) == "Room A" && b(t, {1, 0}) == "Room A");

    // A non-room named like a room: only the name changes.
    splash::Scene plain = scene;
    plain.objects[3].name = "Room B";
    plain.objects[1].name = "Lobby";
    plain.objects[2].portal->roomB = "Room B";
    editor::Document n;
    n.reset(plain);
    CHECK(!n.object({3})->room && n.renameObject({3}, "Floor") == 0);
    CHECK(n.object({3})->name == "Floor" && b(n, {2}) == "Room B" && a(n, {1, 0}) == "Room B");
}

void testRoomsSceneRoundTrip() {
    using namespace roomtest;
    const fs::path dir = g_outDir / "rooms-roundtrip";
    fs::remove_all(dir);
    fs::create_directories(dir);
    splash::Scene s;
    splash::Object room = roomObject("Hall", {1, 2, 3}, {4, 5, 6});
    room.room->offset = {0.5f, -1, 2};
    room.room->start = splash::RoomStart::Hidden;
    room.room->extra.push_back({"label", "\"Great hall\""});
    s.objects.push_back(room);
    splash::Object door;
    door.name = "Door";
    door.portal = splash::PortalComponent{"Hall", "Kitchen", 1.5f, 2.5f, {}};
    door.portal->extra.push_back({"future", "{\"a\":1}"});
    s.objects.push_back(door);
    splash::saveScene(s, dir / "a.scene");
    const splash::Scene l = splash::loadScene(dir / "a.scene");
    CHECK(l.objects.size() == 2);
    if (l.objects.size() != 2) return;
    const splash::Object& lr = l.objects[0];
    CHECK(lr.room && !lr.portal);
    CHECK(lr.room->size == (splash::Vec3{4, 5, 6}) && lr.room->offset == (splash::Vec3{0.5f, -1, 2}));
    CHECK(lr.room->start == splash::RoomStart::Hidden);
    CHECK(lr.room->extra.size() == 1 && lr.room->extra[0].first == "label" &&
          lr.room->extra[0].second == "\"Great hall\"");
    const splash::Object& lp = l.objects[1];
    CHECK(lp.portal && !lp.room);
    CHECK(lp.portal->roomA == "Hall" && lp.portal->roomB == "Kitchen");
    CHECK(lp.portal->width == 1.5f && lp.portal->height == 2.5f);
    CHECK(lp.portal->extra.size() == 1 && lp.portal->extra[0].first == "future");
    CHECK(lp.unknownComponents.empty() && lr.unknownComponents.empty());
    splash::saveScene(l, dir / "b.scene");
    CHECK(readAll(dir / "a.scene") == readAll(dir / "b.scene"));

    // The world box honours offset and rotation; the portal frame honours scale.
    splash::Scene t;
    splash::Object rot = roomObject("Rot", {10, 0, 0}, {2, 2, 4});
    rot.room->offset = {0, 0, 1};
    rot.transform.rotation = {0, 0.70710678f, 0, 0.70710678f};  // +90 about Y: local +Z -> world +X
    t.objects.push_back(rot);
    splash::Object sp;
    sp.name = "Scaled";
    sp.transform.scale = {2, 3, 1};
    sp.portal = splash::PortalComponent{"Rot", "Rot", 2, 2, {}};
    t.objects.push_back(sp);
    const std::vector<splash::FlatObject> flat = splash::flatten(t);
    splash::Vec3 mn, mx;
    splash::roomWorldBox(flat[0], &mn, &mx);
    CHECK(std::fabs(mn.x - 9) < 1e-4f && std::fabs(mx.x - 13) < 1e-4f);
    CHECK(std::fabs(mn.z + 1) < 1e-4f && std::fabs(mx.z - 1) < 1e-4f);
    const splash::PortalFrame f = splash::portalWorldFrame(flat[1]);
    CHECK(std::fabs(f.halfW - 2) < 1e-5f && std::fabs(f.halfH - 3) < 1e-5f);
    CHECK(f.normal == (splash::Vec3{0, 0, 1}) && f.right == (splash::Vec3{1, 0, 0}) && f.up == (splash::Vec3{0, 1, 0}));
}

TEST(Rooms, testRoomsErrors) { testRoomsErrors(); }
TEST(Rooms, testRoomsSceneRoundTrip) { testRoomsSceneRoundTrip(); }
TEST(Rooms, testRoomsEditor) { testRoomsEditor(); }
TEST(Rooms, testRoomRename) { testRoomRename(); }
