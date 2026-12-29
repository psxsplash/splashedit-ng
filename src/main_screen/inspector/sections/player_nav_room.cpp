#include "main_screen/inspector/sections/sections.h"
#include "triggernames.hh"

namespace mainscreen {

void playerSection(ObjectInspector& cx) {
    auto& y = cx.y;
    auto& o = cx.o;
    auto& top = cx.top;
    auto& sectionEnd = cx.sectionEnd;
    auto& compSection = cx.compSection;
    auto& number = cx.number;
    auto& toggleRow = cx.toggleRow;
    auto& navNotes = cx.navNotes;
    auto& navCells = cx.navCells;
    auto& navBake = cx.navBake;
    if (o->player) {
        const splash::PlayerComponent& p = *o->player;
        top = y;
        compSection("s_player", editor::ComponentKind::Player);
        number("pheight", "Height", "Eye height of the player.", p.playerHeight, "m", "pheight", 0.1f, 100,
               [](splash::Object& ob, float v) { ob.player->playerHeight = v; });
        number("pradius", "Radius", "How wide the player is, for walls and the nav bake.", p.playerRadius, "m",
               "pradius", 0.01f, 100, [](splash::Object& ob, float v) { ob.player->playerRadius = v; });
        number("pspeed", "Move speed", "Walking speed.", p.moveSpeed, "m/s", "pspeed", 0, 1000,
               [](splash::Object& ob, float v) { ob.player->moveSpeed = v; });
        number("pjump", "Jump height", "How high a jump goes.", p.jumpHeight, "m", "pjump", 0, 1000,
               [](splash::Object& ob, float v) { ob.player->jumpHeight = v; });
        number("psprint", "Sprint speed", "Running speed, while the sprint button is held.", p.sprintSpeed, "m/s",
               "psprint", 0, 1000, [](splash::Object& ob, float v) { ob.player->sprintSpeed = v; });
        number("pturn", "Turn speed", "How fast the player turns and looks at full stick. Buttons turn at 70% of it.",
               p.turnSpeed, "deg/s", "pturn", 0, 2000, [](splash::Object& ob, float v) { ob.player->turnSpeed = v; });
        toggleRow("psprinttoggle", "Toggle sprint",
                  "On, a press of the sprint button starts sprinting and a second press, or stopping, ends it. Off, "
                  "the player sprints while it is held.",
                  p.sprintToggle, [](splash::Object& ob) { ob.player->sprintToggle = !ob.player->sprintToggle; });
        number(
            "pstick", "Stick buttons",
            "How far a stick must be pushed, 0 to 1, before its directions count as buttons (Input.LSUP and the rest). "
            "Lua can change it with Input.SetAnalogDeadZone.",
            p.stickThreshold, "", "pstick", 0.01f, 1,
            [](splash::Object& ob, float v) { ob.player->stickThreshold = v; });
        number("pgravity", "Gravity", "How fast the player falls. Earth is about 9.8; higher feels snappier.",
               p.gravity, "m/s\xc2\xb2", "pgravity", 0, 1000,
               [](splash::Object& ob, float v) { ob.player->gravity = v; });
        number("pstep", "Step height",
               "Tallest step or ledge the player walks up without jumping. For the nav bake; a Navigation component in "
               "the scene overrides it.",
               p.nav.maxStepHeight, "m", "pstep", 0, 100,
               [](splash::Object& ob, float v) { ob.player->nav.maxStepHeight = v; });
        number("pslope", "Max slope",
               "Steepest ground the player can walk on. For the nav bake; a Navigation component in the scene "
               "overrides it.",
               p.nav.walkableSlopeAngle, "deg", "pslope", 0, 90,
               [](splash::Object& ob, float v) { ob.player->nav.walkableSlopeAngle = v; });
        navCells("p", "player", p.nav, p.playerHeight, p.playerRadius,
                 [](splash::Object& ob) { return &ob.player->nav; });
        navBake("p", "player", p.nav, [](splash::Object& ob) { return &ob.player->nav; });
        navNotes();
        sectionEnd(top);
    }
}

void navigationSection(ObjectInspector& cx) {
    auto& y = cx.y;
    auto& o = cx.o;
    auto& top = cx.top;
    auto& sectionEnd = cx.sectionEnd;
    auto& compSection = cx.compSection;
    auto& number = cx.number;
    auto& navNotes = cx.navNotes;
    auto& navCells = cx.navCells;
    auto& navBake = cx.navBake;
    if (o->navigation) {
        const splash::NavigationComponent& n = *o->navigation;
        top = y;
        compSection("s_nav", editor::ComponentKind::Navigation);
        number("nheight", "Agent height", "Headroom an agent needs to walk somewhere.", n.agentHeight, "m", "nheight",
               0.1f, 100, [](splash::Object& ob, float v) { ob.navigation->agentHeight = v; });
        number("nradius", "Agent radius", "How far walkable ground keeps from walls.", n.agentRadius, "m", "nradius",
               0.01f, 100, [](splash::Object& ob, float v) { ob.navigation->agentRadius = v; });
        number("nstep", "Step height", "Tallest step or ledge an agent walks up. Overrides the Player's.",
               n.nav.maxStepHeight, "m", "nstep", 0, 100,
               [](splash::Object& ob, float v) { ob.navigation->nav.maxStepHeight = v; });
        number("nslope", "Max slope", "Steepest walkable ground. Overrides the Player's.", n.nav.walkableSlopeAngle,
               "deg", "nslope", 0, 90, [](splash::Object& ob, float v) { ob.navigation->nav.walkableSlopeAngle = v; });
        navCells("n", "navigation", n.nav, n.agentHeight, n.agentRadius,
                 [](splash::Object& ob) { return &ob.navigation->nav; });
        navBake("n", "navigation", n.nav, [](splash::Object& ob) { return &ob.navigation->nav; });
        if (!o->player) navNotes();
        sectionEnd(top);
    }
}

// The Shape row of a Trigger or Hit box and its size rows. `ids` starts their
// names: tshape, tradius, theight, tsize. part(object) is the component.
template <typename Part>
static void shapeRows(ObjectInspector& cx, const std::string& ids, const char* shapeTip, const char* boxTip,
                      Part part) {
    const auto& c = part(*cx.o);
    static const char* const shapes[3] = {"Box", "Sphere", "Cylinder"};
    const std::string shapeId = ids + "shape", radiusId = ids + "radius", heightId = ids + "height",
                      sizeId = ids + "size";
    const ImRect sr = cx.row(("l" + shapeId).c_str(), "Shape", shapeTip);
    nameRect("obj." + shapeId, sr);
    const splash::TriggerShape shape = c.shape;
    const splash::Vec3 size = c.size;
    const int pick =
        dropdownMenu(shapeId.c_str(), sr, nullptr, shapes[int(shape)], {shapes[0], shapes[1], shapes[2]}, int(shape));
    if (pick >= 0)
        cx.doc.edit(cx.path, [pick, part](splash::Object& ob) { part(ob).shape = splash::TriggerShape(pick); });
    if (shape == splash::TriggerShape::Box) {
        float sz[3] = {size.x, size.y, size.z};
        cx.commit(vec3Field(sizeId.c_str(), cx.row(("l" + sizeId).c_str(), "Size", boxTip), fmtFixed(size.x).c_str(),
                            fmtFixed(size.y).c_str(), fmtFixed(size.z).c_str(), nullptr, sz),
                  sizeId, [&](splash::Object& ob) {
                      part(ob).size = {std::max(0.0f, sz[0]), std::max(0.0f, sz[1]), std::max(0.0f, sz[2])};
                  });
        return;
    }
    cx.number(radiusId.c_str(), "Radius", "From the middle to the edge, before the object's scale.", size.x * 0.5f, "m",
              radiusId.c_str(), 0, 500,
              [part](splash::Object& ob, float v) { part(ob).size.x = part(ob).size.z = v * 2; });
    if (shape == splash::TriggerShape::Cylinder)
        cx.number(heightId.c_str(), "Height", "From bottom to top.", size.y, "m", heightId.c_str(), 0, 1000,
                  [part](splash::Object& ob, float v) { part(ob).size.y = v; });
}

// A row of letters, one per hit group, that turn on and off; with `player`,
// Player too. Returns the bits to flip.
static uint8_t groupRow(ObjectInspector& cx, const char* id, const char* label, const char* tip, uint8_t on,
                        bool player) {
    const ImRect r = cx.row((std::string("l") + id).c_str(), label, tip);
    const float gap = space::xxs, wide = player ? 46.0f : 0.0f;
    const float w = (r.GetWidth() - gap * splash::kHitGroups - (player ? wide : -gap)) / splash::kHitGroups;
    uint8_t flip = 0;
    float x = r.Min.x;
    for (int i = 0; i < (player ? 8 : splash::kHitGroups); i++) {
        static const char* const names[8] = {"A", "B", "C", "D", "E", "F", "G", "Player"};
        const ImRect cell(ImVec2(x, r.Min.y), ImVec2(x + (i == 7 ? wide : w), r.Max.y));
        x = cell.Max.x + gap;
        const std::string cid = std::string(id) + names[i];
        const bool lit = on >> i & 1;
        const Hit h = interact(cid.c_str(), cell);
        cx.dl->AddRectFilled(cell.Min, cell.Max,
                             lit         ? kind::hitBox
                             : h.hovered ? color::hover
                                         : color::field,
                             radius::field);
        textCentered(cx.dl, cell, cx.f.semibold, type::caption, lit ? rgb(0x14161a) : color::textDim, names[i]);
        nameRect("obj." + cid, cell);
        if (h.clicked) flip |= uint8_t(1 << i);
    }
    return flip;
}

void hitBoxSection(ObjectInspector& cx) {
    auto& doc = cx.doc;
    auto& y = cx.y;
    auto& o = cx.o;
    auto& path = cx.path;
    if (!o->hitBox) return;
    const splash::HitBoxComponent hb = *o->hitBox;
    const float top = y;
    cx.top = top;
    cx.compSection("s_hitbox", editor::ComponentKind::HitBox);
    shapeRows(cx, "h",
              "What other hit boxes touch. A Sphere or an upright Cylinder ignores the object's rotation, and a Box "
              "does not turn with the object in the game.",
              "The box, in metres, before the object's scale.", [](auto& ob) -> auto& { return *ob.hitBox; });
    float ce[3] = {hb.center.x, hb.center.y, hb.center.z};
    cx.commit(vec3Field("hcenter", cx.row("lhcenter", "Centre", "Where the middle is, from the object's position."),
                        fmtFixed(ce[0]).c_str(), fmtFixed(ce[1]).c_str(), fmtFixed(ce[2]).c_str(), nullptr, ce),
              "hcenter", [&](splash::Object& ob) { ob.hitBox->center = {ce[0], ce[1], ce[2]}; });
    if (o->mesh && button("hfit", ImVec2(cx.x0 + space::sm + cx.lw, y + space::xxs), icon::maximize, "Fit to mesh",
                          ButtonKind::Secondary, nullptr, "Sets the size and the centre from the mesh."))
        doc.edit(path, [&doc](splash::Object& ob) { fitHitBox(doc, ob); });
    if (o->mesh) y += cx.rowH + space::xs;
    if (const uint8_t flip =
            groupRow(cx, "hgroups", "In groups",
                     "What this object is. Objects that hit one of these groups get onCollision when they touch it.",
                     hb.groups, false))
        doc.edit(path, [flip](splash::Object& ob) { ob.hitBox->groups ^= flip; });
    if (const uint8_t flip = groupRow(cx, "hhits", "Hits",
                                      "This object's script gets onCollision(self, other) when it touches an object in "
                                      "one of these groups, and onCollideWithPlayer(self) for Player.",
                                      hb.hits, true))
        doc.edit(path, [flip](splash::Object& ob) { ob.hitBox->hits ^= flip; });
    cx.sectionEnd(top);
}

void triggerSection(ObjectInspector& cx) {
    auto& st = cx.st;
    auto& dl = cx.dl;
    auto& doc = cx.doc;
    auto& f = cx.f;
    auto& y = cx.y;
    auto& o = cx.o;
    auto& x0 = cx.x0;
    auto& x1 = cx.x1;
    auto& path = cx.path;
    auto& offVia = cx.offVia;
    auto& lw = cx.lw;
    auto& top = cx.top;
    auto& row = cx.row;
    auto& sectionEnd = cx.sectionEnd;
    auto& report = cx.report;
    auto& compSection = cx.compSection;
    if (o->trigger) {
        const splash::TriggerComponent& tr = *o->trigger;
        top = y;
        compSection("s_trigger", editor::ComponentKind::Trigger);
        shapeRows(cx, "t",
                  "What the player walks into. A Sphere or an upright Cylinder has no corners to catch on; "
                  "a Cylinder ignores the object's rotation.",
                  "The box, in metres, centred on the object.", [](auto& ob) -> auto& { return *ob.trigger; });
        bool found = !tr.lua.empty() && doc.fileExists(tr.lua);
        if (slotField(st, doc, static_cast<int>(AssetSlot::TriggerLua), path, "tlua", "obj.tlua",
                      row("ltlua", "Script",
                          "The script, blocks or Lua, that gets the enter and exit calls. Click to pick one."),
                      icon::fileCode, tr.lua.empty() || found ? kind::script : color::warn,
                      tr.lua.empty() ? "None" : fileName(tr.lua).c_str(), nullptr))
            pickAsset(AssetSlot::TriggerLua, path);
        if (!tr.lua.empty()) {
            if (button("edittlua", ImVec2(x0 + space::sm + lw, y + space::xxs), icon::fileCode,
                       found ? "Edit script" : "Create script", ButtonKind::Secondary, nullptr,
                       "Opens the file in the script editor, beside the Scene."))
                openScript(st, doc, tr.lua);
        } else {
            if (auto lang = newScriptButtons(
                    "newtblocks", "newtlua", ImVec2(x0 + space::sm + lw, y + space::xxs), x1 - space::sm,
                    "Writes scripts/<object name>_trigger.blocks with when-the-player-enters and -leaves stacks, and "
                    "opens it.",
                    "Writes scripts/<object name>_trigger.lua with onTriggerEnter and onTriggerExit, and opens it."))
                newScript(st, doc, &path, *lang, true);
        }
        y += size::field + space::sm;
        {
            // The index the scripts get: this box's place in the splashpack's
            // trigger records (splash::exportedTriggers, the export's order).
            // Looked up again: a new script above may have edited the scene.
            const splash::Object* self = doc.object(path);
            const int ti = doc.inPrefabMode() ? -1 : splash::exportedTriggerIndex(doc.scene(), self);
            std::string shown;
            ImU32 col = color::textDim;
            if (doc.inPrefabMode()) {
                shown = "Per instance: open the scene to see it", col = color::textFaint;
            } else if (ti < 0) {
                shown = !self || !self->active ? "None: off, not exported"
                        : offVia.empty()       ? "None: not exported"
                                               : "None: not exported, '" + offVia + "' is off";
                col = color::textFaint;
            } else {
                shown = std::to_string(ti);
                if (ti >= splash::kEngineTriggerBoxes)
                    shown += ": past psxsplash's " + std::to_string(splash::kEngineTriggerBoxes) +
                             " trigger boxes, it never fires",
                        col = color::warn;
            }
            const ImRect fr =
                row("ltindex", "Index",
                    "The index psxsplash passes to onTriggerEnter(index) and onTriggerExit(index) for this box: "
                    "its place among the scene's exported Trigger boxes, in hierarchy order. Adding, moving or "
                    "turning off a Trigger above it changes it.");
            nameRect("obj.tindex", fr);
            text(dl, ImVec2(fr.Min.x, centerY(f.regular, type::body, fr.Min.y, fr.Max.y)), f.regular, type::body, col,
                 shown.c_str());
            // The same box in a script: its object's name.
            if (ti >= 0) {
                int twin = -1;
                const std::vector<splash::FlatObject> flat = splash::flatten(doc.scene());
                const std::vector<const splash::FlatObject*> boxes = splash::exportedTriggers(flat);
                for (int i = 0; i < ti && twin < 0; i++)
                    if (boxes[size_t(i)]->object->name == self->name) twin = i;
                const std::string expr = twin < 0
                                             ? splash::triggerBoxExpr(self->name)
                                             : "Same name as Trigger " + std::to_string(twin) + ": rename the object";
                const ImRect nr = row(
                    "ltname", "In scripts",
                    "How a script writes this box's index, by the object's name: Trigger.IsInside(TriggerBoxes.Door), "
                    "or index == TriggerBoxes.Door in onTriggerEnter. It stays right when other Triggers come and go.");
                nameRect("obj.tname", nr);
                text(dl, ImVec2(nr.Min.x, centerY(f.regular, type::body, nr.Min.y, nr.Max.y)), f.regular, type::body,
                     twin < 0 ? color::textDim : color::warn, expr.c_str());
                report("tname", "trigger name: " + expr);
            }
            report("tindex", "trigger: " + (self ? self->name : std::string()) + " index " +
                                 (ti < 0 ? std::string("none") : std::to_string(ti)));
        }
        static const std::string zoneTip = reverbTip(
            "SPU reverb while the player is in the box: a reverb zone. The smallest zone around the player wins over "
            "Rooms "
            "and the scene's. None: the box only runs its script.");
        const int zp = reverbCombo("obj.treverb", row("ltreverb", "Reverb", zoneTip.c_str()), tr.reverb, "None");
        if (zp >= 0) doc.edit(path, [zp](splash::Object& ob) { ob.trigger->reverb = zp; });
        report("triggerreverb", "reverb: trigger " + o->name + " " + reverbKey(tr.reverb));
        sectionEnd(top);
    }
}

void roomSection(ObjectInspector& cx) {
    auto& st = cx.st;
    auto& dl = cx.dl;
    auto& doc = cx.doc;
    auto& f = cx.f;
    auto& y = cx.y;
    auto& o = cx.o;
    auto& path = cx.path;
    auto& offVia = cx.offVia;
    auto& top = cx.top;
    auto& row = cx.row;
    auto& sectionEnd = cx.sectionEnd;
    auto& commit = cx.commit;
    auto& report = cx.report;
    auto& compSection = cx.compSection;
    auto& nameVec3 = cx.nameVec3;
    if (o->room) {
        const splash::RoomComponent& rm = *o->room;
        top = y;
        compSection("s_room", editor::ComponentKind::Room);
        float sz[3] = {rm.size.x, rm.size.y, rm.size.z};
        const ImRect szr =
            row("lrsize", "Size", "The room's box, in metres. Static geometry mostly inside it belongs to the room.");
        nameVec3("obj.rsize", szr);
        commit(vec3Field("rsize", szr, fmtFixed(rm.size.x).c_str(), fmtFixed(rm.size.y).c_str(),
                         fmtFixed(rm.size.z).c_str(), nullptr, sz),
               "rsize", [&](splash::Object& ob) {
                   ob.room->size = {std::max(0.0f, sz[0]), std::max(0.0f, sz[1]), std::max(0.0f, sz[2])};
               });
        float off[3] = {rm.offset.x, rm.offset.y, rm.offset.z};
        const ImRect ofr = row("lroffset", "Offset", "Where the box's centre sits, in metres, from the object.");
        nameVec3("obj.roffset", ofr);
        commit(vec3Field("roffset", ofr, fmtFixed(rm.offset.x).c_str(), fmtFixed(rm.offset.y).c_str(),
                         fmtFixed(rm.offset.z).c_str(), nullptr, off),
               "roffset", [&](splash::Object& ob) { ob.room->offset = {off[0], off[1], off[2]}; });
        static const std::string roomTip = reverbTip(
            "SPU reverb while the camera is in this room; switched at the portals. Scene's: the scene's preset. A "
            "trigger "
            "zone with a preset wins inside it.");
        const int rvp = reverbCombo("obj.rreverb", row("lrreverb", "Reverb", roomTip.c_str()), rm.reverb, "Scene's");
        if (rvp >= 0) doc.edit(path, [rvp](splash::Object& ob) { ob.room->reverb = rvp; });
        report("roomreverb", "reverb: room " + o->name + " " + reverbKey(rm.reverb));
        {
            const ImRect sr =
                row("lrstart", "At start",
                    "What the game draws of this room when the scene loads. Through portals: when the camera is in it "
                    "or sees it through a portal. Hidden: never. Always: every frame, for rooms without portals; what "
                    "is seen "
                    "through its own portals is not. "
                    "Scripts (Room.SetVisible) and room tracks change it.");
            nameRect("obj.rstart", sr);
            static const char* const starts[3] = {"Through portals", "Hidden", "Always"};
            const int pick = dropdownMenu("obj.rstart", sr, nullptr, starts[int(rm.start)],
                                          {starts[0], starts[1], starts[2]}, int(rm.start));
            if (pick >= 0) doc.edit(path, [pick](splash::Object& ob) { ob.room->start = splash::RoomStart(pick); });
        }
        // What the last live export made of this room. Drawn from the first
        // frame, so nothing below moves when the export lands.
        const std::optional<splash::ExportResult>& res = st.live.result();
        std::string line = "Not exported yet";
        ImU32 tone = color::textFaint;
        if (res && !res->ok()) {
            line = "Export failed: see problems";
            tone = color::bad;
        } else if (res) {
            line = !o->active        ? "Not exported: the object is off"
                   : !offVia.empty() ? "Not exported: '" + offVia + "' is off"
                                     : "Not in the last export";
            for (const splash::ExportStats::RoomSummary& rs : res->stats.rooms)
                if (rs.name == o->name) {
                    line = std::to_string(rs.triRefs) + (rs.triRefs == 1 ? " triangle, " : " triangles, ") +
                           std::to_string(rs.cells) + (rs.cells == 1 ? " cell, " : " cells, ") +
                           std::to_string(rs.portals) + (rs.portals == 1 ? " portal" : " portals");
                    tone = color::textDim;
                }
        }
        const ImRect sr = row("lrstats", "Exported",
                              "From the last export: the triangles drawn with this room (shared ones near a portal "
                              "count in both rooms), the cells it is split into for culling, and its portals.");
        nameRect("obj.rstats", sr);
        text(dl, ImVec2(sr.Min.x, centerY(f.regular, type::body, sr.Min.y, sr.Max.y)), f.regular, type::body, tone,
             line.c_str());
        report("room", "room: " + o->name + " " + line);
        sectionEnd(top);
    }
}

}  // namespace mainscreen
