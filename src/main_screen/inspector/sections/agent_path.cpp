#include "main_screen/inspector/sections/sections.h"

namespace mainscreen {

void agentSection(ObjectInspector& cx) {
    auto& st = cx.st;
    auto& dl = cx.dl;
    auto& doc = cx.doc;
    auto& view = cx.view;
    auto& f = cx.f;
    auto& y = cx.y;
    auto& o = cx.o;
    auto& x0 = cx.x0;
    auto& x1 = cx.x1;
    auto& path = cx.path;
    auto& rowH = cx.rowH;
    auto& top = cx.top;
    auto& row = cx.row;
    auto& sectionEnd = cx.sectionEnd;
    auto& card = cx.card;
    auto& commit = cx.commit;
    auto& report = cx.report;
    auto& toggleRow = cx.toggleRow;
    auto& dimFrom = cx.dimFrom;
    auto& compSection = cx.compSection;
    auto& number = cx.number;
    auto& nameVec3 = cx.nameVec3;
    if (o->agent) {
        // A copy: every edit below goes through doc.edit.
        const splash::AgentComponent ag = *o->agent;
        const std::string name = o->name;
        top = y;
        compSection("s_agent", editor::ComponentKind::Agent);
        // Wrapped text across the section from its left edge, named for scripted tests.
        auto caption = [&](const std::string& id, const std::string& t, ImU32 col) {
            namedCaption(dl, f, x0, x1, y, id, t, col);
        };
        toggleRow("agenabled", "Start enabled",
                  "On, the agent runs from the moment the scene loads. Off, it waits for Agent.SetEnabled(self, true).",
                  ag.startEnabled, [](splash::Object& ob) { ob.agent->startEnabled = !ob.agent->startEnabled; });
        number("agspeed", "Move speed", "How fast it walks, in metres per second (stored per frame at 30 fps).",
               ag.moveSpeed, "m/s", "agspeed", 0, 100, [](splash::Object& ob, float v) { ob.agent->moveSpeed = v; });
        number("agstop", "Stop distance", "How close to a waypoint or target counts as arrived.", ag.stopDistance, "m",
               "agstop", 0, 100, [](splash::Object& ob, float v) { ob.agent->stopDistance = v; });
        toggleRow("agvision", "Vision", "Sees the player (or its target) inside the cone drawn in the viewport.",
                  ag.vision, [](splash::Object& ob) { ob.agent->vision = !ob.agent->vision; });
        const float visTop = y;
        number("agrange", "Vision range",
               "How far it sees. The console measures the larger of the X and Z distances, so the range is a square "
               "around "
               "the agent, not a circle: the cone in the viewport is cut by that square. 0 sees nothing.",
               ag.visionRange, "m", "agrange", 0, 1000, [](splash::Object& ob, float v) { ob.agent->visionRange = v; });
        number("agfov", "Field of view",
               "The whole cone, in degrees, centred on the way the object faces (its local +Z). 360 sees all around.",
               ag.fov, "deg", "agfov", 1, 360, [](splash::Object& ob, float v) { ob.agent->fov = v; });
        number(
            "agdepth", "Region hops",
            "How many nav regions away the target may be and still be seen: 0 is the agent's own region only, at most "
            "8.",
            float(ag.visionRegionDepth), "hops", "agdepth", 0, 8,
            [](splash::Object& ob, float v) { ob.agent->visionRegionDepth = int(std::lround(v)); }, 0);
        if (!ag.vision) dimFrom(visTop);
        number("aghear", "Hearing range",
               "How far it hears, as a square like the vision range (drawn in blue). 0 hears nothing.", ag.hearingRange,
               "m", "aghear", 0, 1000, [](splash::Object& ob, float v) { ob.agent->hearingRange = v; });
        number(
            "agalert", "Alert timeout",
            "Frames after it last sensed the target before onTargetLost runs. The console runs 60 frames a second (50 "
            "on PAL).",
            float(ag.alertTimeout), "frames", "agalert", 0, 65535,
            [](splash::Object& ob, float v) { ob.agent->alertTimeout = int(std::lround(v)); }, 0);

        // Waypoints: patrolled in order, then back to the first.
        {
            const ImRect hr = row("lagwps", "Waypoints",
                                  "Patrol points, in world metres. It walks them in order and loops; the PS1 keeps 8. "
                                  "Drag the numbered markers in the viewport to move them.");
            const std::string count = std::to_string(ag.waypoints.size()) + " of 8";
            text(dl, ImVec2(hr.Min.x, centerY(f.regular, type::body, hr.Min.y, hr.Max.y)), f.regular, type::body,
                 ag.waypoints.size() > 8 ? color::warn : color::textDim, count.c_str());
            // The object's own world position and the viewport's centre.
            splash::Vec3 here = o->transform.position;
            {
                const splash::Object* self = doc.object(path);
                for (const splash::FlatObject& fo : splash::flatten(doc.scene()))
                    if (fo.object == self) here = fo.localToWorld.position();
            }
            const viewport::Vec3 pv = view.pivot();
            // On the object's own height: the camera's pivot is often up in the air.
            const splash::Vec3 centre{pv.x, here.y, -pv.z};
            // A waypoint dragged by its number moves along the patrol.
            RowDrag wpDrag("agwpdrag", int(ag.waypoints.size()));
            for (size_t i = 0; i < ag.waypoints.size(); i++) {
                ImGui::PushID(int(i));
                const std::string lid = "lagwp" + std::to_string(i), label = std::to_string(i + 1);
                // A narrow label (the number), so the three fields keep their width.
                const ImRect wrow(ImVec2(x0 + space::sm, y), ImVec2(x1 - space::sm, y + rowH));
                y += rowH;
                wpDrag.row(int(i), wrow, ImRect(wrow.Min, ImVec2(wrow.Min.x + 22, wrow.Max.y)), "Waypoint " + label);
                const ImRect wr = property(
                    lid.c_str(), wrow, 22, label.c_str(),
                    i < 8 ? "A waypoint's world position, in metres." : "Past the 8th: the export leaves it out.");
                const float bs = 24, gap = 2;
                const ImRect fr(wr.Min, ImVec2(wr.Max.x - 3 * (bs + gap), wr.Max.y));
                const std::string wn = "obj.agwp" + std::to_string(i);
                nameVec3(wn, fr);
                const splash::Vec3 p = ag.waypoints[i];
                float v[3] = {p.x, p.y, p.z};
                commit(vec3Field("agwp", fr, fmtFixed(p.x).c_str(), fmtFixed(p.y).c_str(), fmtFixed(p.z).c_str(),
                                 nullptr, v),
                       "agwp" + std::to_string(i), [&, i](splash::Object& ob) {
                           if (i < ob.agent->waypoints.size()) ob.agent->waypoints[i] = {v[0], v[1], v[2]};
                       });
                const float cy = wr.GetCenter().y;
                auto small = [&](int k) {
                    const float bx0 = fr.Max.x + gap + float(k) * (bs + gap);
                    return ImRect(ImVec2(bx0, cy - bs * 0.5f), ImVec2(bx0 + bs, cy + bs * 0.5f));
                };
                const ImRect ur = small(0), dr = small(1), xr = small(2);
                nameRect(wn + ".up", ur);
                nameRect(wn + ".down", dr);
                nameRect(wn + ".del", xr);
                if (iconButton("up", ur, icon::arrowUp, false, "Move it earlier in the patrol", color::textDim, i > 0))
                    doc.edit(path, [i](splash::Object& ob) {
                        std::swap(ob.agent->waypoints[i], ob.agent->waypoints[i - 1]);
                    });
                if (iconButton("down", dr, icon::arrowDown, false, "Move it later in the patrol", color::textDim,
                               i + 1 < ag.waypoints.size()))
                    doc.edit(path, [i](splash::Object& ob) {
                        std::swap(ob.agent->waypoints[i], ob.agent->waypoints[i + 1]);
                    });
                if (iconButton("del", xr, icon::trash, false, "Delete the waypoint", color::textDim, true))
                    doc.edit(path, [i](splash::Object& ob) {
                        ob.agent->waypoints.erase(ob.agent->waypoints.begin() + long(i));
                    });
                ImGui::PopID();
            }
            if (auto mv = wpDrag.end(dl))
                doc.edit(path, [mv](splash::Object& ob) { ui::moveItem(ob.agent->waypoints, mv->first, mv->second); });
            float bw = 0;
            const ImVec2 bat(x0 + space::sm, y + space::xs);
            if (button("agaddobj", bat, icon::plus, "At object", ButtonKind::Secondary, &bw,
                       "Adds a waypoint where the object stands."))
                doc.edit(path, [here](splash::Object& ob) { ob.agent->waypoints.push_back(here); });
            if (button("agaddview", bat + ImVec2(bw + space::sm, 0), icon::plus, "At view centre",
                       ButtonKind::Secondary, nullptr,
                       "Adds a waypoint under the point the viewport camera orbits (the centre of the view), at the "
                       "object's height."))
                doc.edit(path, [centre](splash::Object& ob) { ob.agent->waypoints.push_back(centre); });
            y += size::field + 6 + space::xs + space::sm;
        }

        // The clip each state plays, from the object's skin.
        std::string clipLine, clipOnce;
        if (!o->skin) {
            caption("obj.agclips",
                    "State clips: add a Skinned animation component to this object to play a clip per state.",
                    color::textFaint);
        } else {
            const splash::SkinComponent& sk = *o->skin;
            // Clip names from the last export when it baked this skin, else the file names.
            std::vector<std::string> names;
            const std::optional<splash::ExportResult>& lr = st.live.result();
            if (lr && lr->ok())
                for (const splash::ExportStats::SkinInfo& k : lr->stats.skins)
                    if (k.object == name && k.clips.size() == sk.clips.size())
                        for (const auto& c : k.clips) names.push_back(c.name);
            if (names.size() != sk.clips.size()) {
                names.clear();
                for (const std::string& c : sk.clips) {
                    const std::optional<ClipInfo> ci = clipInfo(doc.projectRoot() / std::filesystem::path(c));
                    names.push_back(ci ? ci->name : std::filesystem::path(c).stem().string());
                }
            }
            // Whether each clip loops, from its file: a state's clip takes
            // its loop from there on the console.
            std::vector<std::optional<bool>> loops;
            for (const std::string& c : sk.clips)
                loops.push_back(clipLoops(doc.projectRoot() / std::filesystem::path(c)));
            auto withLoop = [&](size_t c) {
                return names[c] + (!loops[c] ? std::string() : *loops[c] ? " (loops)" : " (plays once)");
            };
            std::vector<std::string> labels;
            for (size_t c = 0; c < names.size(); c++) labels.push_back(withLoop(c));
            std::vector<const char*> items{"None"};
            for (const std::string& n : labels) items.push_back(n.c_str());
            for (int s = 0; s < splash::kAgentStates; s++) {
                const int c = ag.stateClips[size_t(s)];
                const std::string lid = std::string("lagclip") + std::to_string(s), id = "agclip" + std::to_string(s);
                const ImRect cr = row(lid.c_str(), splash::kAgentStateNames[s],
                                      "The skin clip the agent plays when it enters this state.");
                nameRect("obj." + id, cr);
                const std::string shown = c < 0                   ? std::string("None")
                                          : c < int(names.size()) ? labels[size_t(c)]
                                                                  : "Clip " + std::to_string(c + 1) + " (missing)";
                const int pick = dropdownMenu(id.c_str(), cr, nullptr, shown.c_str(), items, c + 1);
                if (pick >= 0)
                    doc.edit(path, [s, pick](splash::Object& ob) { ob.agent->stateClips[size_t(s)] = pick - 1; });
            }
            // A state it stays in for a while (Idle, Patrol, Seek, Flee,
            // Wander) on a clip that plays once freezes on its last frame.
            // One card per clip, naming the states; its fix makes it loop.
            for (size_t c = 0; c < names.size(); c++) {
                if (!loops[c] || *loops[c]) continue;
                std::vector<std::string> states;
                for (int s = 0; s < splash::kAgentStates; s++)
                    if (splash::agentStateHolds(s) && ag.stateClips[size_t(s)] == int(c))
                        states.push_back(splash::kAgentStateNames[s]);
                if (states.empty()) continue;
                std::string who = states[0];
                for (size_t k = 1; k < states.size(); k++) who += (k + 1 == states.size() ? " and " : ", ") + states[k];
                const std::string body =
                    who + (states.size() > 1 ? " use '" : " uses '") + names[c] +
                    "', which plays once: it will hold its last frame. Make the clip loop (Skinned animation) "
                    "or pick another.";
                const std::string id = "agonce" + std::to_string(c);
                if (card(id.c_str(), "Clip plays once", body, "Make it loop"))
                    if (std::string why = editor::setAnimLoop(doc, sk.clips[c], true); !why.empty())
                        notify(st, "Can't change the clip: " + why, true);
                clipOnce += (clipOnce.empty() ? "" : ",") + names[c];
            }
        }
        for (int s = 0; s < splash::kAgentStates; s++)
            clipLine += (s ? "," : "") + std::to_string(ag.stateClips[size_t(s)]);
        // The clips held states play once, as the cards above warn.
        report("agentonce",
               o->skin ? "agent: " + name + " plays once: " + (clipOnce.empty() ? std::string("none") : clipOnce)
                       : std::string());

        // What the export will warn about, and the nav bake agents need.
        std::vector<std::string> warns = splash::agentWarnings(*o);
        {
            const std::optional<splash::ExportResult>& lr = st.live.result();
            if (lr && lr->ok() && lr->stats.navRegions == 0) warns.push_back(splash::agentNoNavWarning(name));
        }
        std::string warnText;
        for (const std::string& wl : warns) {
            // "<name>: agent has 9 waypoints ..." reads as "Has 9 waypoints ..." here.
            std::string t = wl.rfind(name + ": agent ", 0) == 0 ? wl.substr(name.size() + 8) : wl;
            if (!t.empty()) t[0] = char(std::toupper(static_cast<unsigned char>(t[0])));
            warnText += (warnText.empty() ? "" : "\n") + t + (t.back() == '.' ? "" : ".");
        }
        if (!warnText.empty()) caption("obj.agwarn", warnText, color::warn);

        const size_t bytes = splash::agentBytes(ag);
        {
            const ImRect cr = row("lagcost", "Export",
                                  "What the agent adds to the splashpack: a 28-byte record and 12 bytes per waypoint.");
            nameRect("obj.agcost", cr);
            const std::string t = "28 + 12 x " + std::to_string(std::min<size_t>(ag.waypoints.size(), 8)) + " = " +
                                  std::to_string(bytes) + " bytes";
            text(dl, ImVec2(cr.Min.x, centerY(f.regular, type::body, cr.Min.y, cr.Max.y)), f.regular, type::body,
                 color::textDim, t.c_str());
        }
        caption("obj.aglua",
                "Lua drives it with Agent.* on self or Actor.Find(\"" + name +
                    "\"): Agent.GetState, SetState, MoveTo, Stop, CanSee. Events: onStateEnter, onPatrolPoint, "
                    "onTargetSeen, onTargetLost.",
                color::textFaint);
        report("agent", "agent: " + name + " enabled " + (ag.startEnabled ? "on" : "off") + " speed " +
                            fmtShort(ag.moveSpeed) + " stop " + fmtShort(ag.stopDistance) + " vision " +
                            (ag.vision ? "on" : "off") + " range " + fmtShort(ag.visionRange) + " fov " +
                            fmtShort(ag.fov) + " depth " + std::to_string(ag.visionRegionDepth) + " hearing " +
                            fmtShort(ag.hearingRange) + " alert " + std::to_string(ag.alertTimeout) + " waypoints " +
                            std::to_string(ag.waypoints.size()) + " clips " + clipLine + " bytes " +
                            std::to_string(bytes) + " warnings " + std::to_string(warns.size()));
        sectionEnd(top);
    }
}

void pathSection(ObjectInspector& cx) {
    auto& dl = cx.dl;
    auto& doc = cx.doc;
    auto& view = cx.view;
    auto& f = cx.f;
    auto& y = cx.y;
    auto& o = cx.o;
    auto& x0 = cx.x0;
    auto& x1 = cx.x1;
    auto& path = cx.path;
    auto& rowH = cx.rowH;
    auto& top = cx.top;
    auto& row = cx.row;
    auto& sectionEnd = cx.sectionEnd;
    auto& commit = cx.commit;
    auto& report = cx.report;
    auto& toggleRow = cx.toggleRow;
    auto& compSection = cx.compSection;
    auto& number = cx.number;
    auto& nameVec3 = cx.nameVec3;
    if (o->path) {
        // A copy: every edit below goes through doc.edit.
        const splash::PathComponent pc = *o->path;
        const std::string name = o->name;
        top = y;
        compSection("s_path", editor::ComponentKind::Path);
        auto caption = [&](const std::string& id, const std::string& t, ImU32 col) {
            namedCaption(dl, f, x0, x1, y, id, t, col);
        };
        // This object as the scene places it: the curve, and world <-> object space for new points.
        const splash::Object* self = doc.object(path);
        splash::FlatObject me{};
        bool found = false;
        int followers = 0;
        for (const splash::FlatObject& fo : splash::flatten(doc.scene())) {
            if (fo.object == self) me = fo, found = true;
            if (fo.object->followPath && fo.object->followPath->path == name) followers++;
        }
        const splash::PathCurve curve = found ? splash::worldCurve(me) : splash::PathCurve{};
        auto toLocal = [&](splash::Vec3 w) {
            if (!found) return w;
            const splash::Quat q = me.worldRotation;
            const splash::Vec3 rl = splash::rotate({-q.x, -q.y, -q.z, q.w}, w - me.worldPosition);
            auto dv = [](float a, float b) { return b != 0.f ? a / b : 0.f; };
            return splash::Vec3{dv(rl.x, me.lossyScale.x), dv(rl.y, me.lossyScale.y), dv(rl.z, me.lossyScale.z)};
        };
        toggleRow("pathclosed", "Closed", "Joins the last point back to the first, so a loop has no jump.", pc.closed,
                  [](splash::Object& ob) { ob.path->closed = !ob.path->closed; });
        number("pathspeed", "Speed", "How fast followers ride it, in metres per second; a follower can set its own.",
               pc.speed, "m/s", "pathspeed", 0, 100, [](splash::Object& ob, float v) { ob.path->speed = v; });
        {
            const char* modes[3] = {"Once", "Loop", "Ping-pong"};
            const int cur = int(pc.mode);
            const ImRect mr = row("lpathmode", "Mode",
                                  "Once stops at the end. Loop starts over (an open path jumps back to its first "
                                  "point). Ping-pong turns round at each end.");
            nameRect("obj.pathmode", mr);
            const int pick = dropdownMenu("pathmode", mr, nullptr, modes[cur], {modes[0], modes[1], modes[2]}, cur);
            if (pick >= 0 && pick != cur)
                doc.edit(path, [pick](splash::Object& ob) { ob.path->mode = splash::PathMode(pick); });
        }
        toggleRow("pathauto", "Autostart",
                  "Followers start riding when the scene loads. Off, they wait for Path.Start.", pc.autostart,
                  [](splash::Object& ob) { ob.path->autostart = !ob.path->autostart; });
        {
            const ImRect hr =
                row("lpathpts", "Points",
                    "The curve passes through these, in order, in the object's own space (they move with it). "
                    "Drag the numbered dots in the viewport to move them.");
            const std::string count = std::to_string(pc.points.size());
            text(dl, ImVec2(hr.Min.x, centerY(f.regular, type::body, hr.Min.y, hr.Max.y)), f.regular, type::body,
                 pc.points.size() < 2 ? color::warn : color::textDim, count.c_str());
            // A point dragged by its number moves along the path.
            RowDrag ptDrag("pathptdrag", int(pc.points.size()));
            for (size_t i = 0; i < pc.points.size(); i++) {
                ImGui::PushID(int(i) + 4000);
                const std::string lid = "lpathpt" + std::to_string(i), label = std::to_string(i + 1);
                const ImRect wrow(ImVec2(x0 + space::sm, y), ImVec2(x1 - space::sm, y + rowH));
                y += rowH;
                ptDrag.row(int(i), wrow, ImRect(wrow.Min, ImVec2(wrow.Min.x + 22, wrow.Max.y)), "Point " + label);
                const ImRect wr =
                    property(lid.c_str(), wrow, 22, label.c_str(), "A point, in the object's space, in metres.");
                const float bs = 24, gap = 2;
                const ImRect fr(wr.Min, ImVec2(wr.Max.x - 4 * (bs + gap), wr.Max.y));
                const std::string wn = "obj.pathpt" + std::to_string(i);
                nameVec3(wn, fr);
                const splash::Vec3 p = pc.points[i];
                float v[3] = {p.x, p.y, p.z};
                commit(vec3Field("pathpt", fr, fmtFixed(p.x).c_str(), fmtFixed(p.y).c_str(), fmtFixed(p.z).c_str(),
                                 nullptr, v),
                       "pathpt" + std::to_string(i), [&, i](splash::Object& ob) {
                           if (i < ob.path->points.size()) ob.path->points[i] = {v[0], v[1], v[2]};
                       });
                const float cy = wr.GetCenter().y;
                auto small = [&](int k) {
                    const float bx0 = fr.Max.x + gap + float(k) * (bs + gap);
                    return ImRect(ImVec2(bx0, cy - bs * 0.5f), ImVec2(bx0 + bs, cy + bs * 0.5f));
                };
                const ImRect ir = small(0), ur = small(1), dr = small(2), xr = small(3);
                nameRect(wn + ".ins", ir);
                nameRect(wn + ".up", ur);
                nameRect(wn + ".down", dr);
                nameRect(wn + ".del", xr);
                if (iconButton("ins", ir, icon::plus, false, "Insert a point after this one, half way to the next",
                               color::textDim, true))
                    doc.edit(path, [i](splash::Object& ob) {
                        std::vector<splash::Vec3>& pts = ob.path->points;
                        if (i >= pts.size()) return;
                        splash::Vec3 np;
                        if (i + 1 < pts.size())
                            np = (pts[i] + pts[i + 1]) * 0.5f;
                        else if (ob.path->closed && pts.size() > 1)
                            np = (pts[i] + pts[0]) * 0.5f;
                        else if (i > 0)
                            np = pts[i] * 2.f - pts[i - 1];  // carry on the way the end points
                        else
                            np = pts[i] + splash::Vec3{1, 0, 0};
                        pts.insert(pts.begin() + long(i) + 1, np);
                    });
                if (iconButton("up", ur, icon::arrowUp, false, "Move it earlier along the path", color::textDim, i > 0))
                    doc.edit(path, [i](splash::Object& ob) { std::swap(ob.path->points[i], ob.path->points[i - 1]); });
                if (iconButton("down", dr, icon::arrowDown, false, "Move it later along the path", color::textDim,
                               i + 1 < pc.points.size()))
                    doc.edit(path, [i](splash::Object& ob) { std::swap(ob.path->points[i], ob.path->points[i + 1]); });
                if (iconButton("del", xr, icon::trash, false, "Delete the point", color::textDim, true))
                    doc.edit(path,
                             [i](splash::Object& ob) { ob.path->points.erase(ob.path->points.begin() + long(i)); });
                ImGui::PopID();
            }
            if (auto mv = ptDrag.end(dl))
                doc.edit(path, [mv](splash::Object& ob) { ui::moveItem(ob.path->points, mv->first, mv->second); });
            const viewport::Vec3 pv = view.pivot();
            const float hereY = found ? me.worldPosition.y : o->transform.position.y;
            const splash::Vec3 centre = toLocal({pv.x, hereY, -pv.z});
            const ImVec2 bat(x0 + space::sm, y + space::xs);
            if (button("pathaddview", bat, icon::plus, "At view centre", ButtonKind::Secondary, nullptr,
                       "Adds a point at the end, under the point the viewport camera orbits, at the object's height."))
                doc.edit(path, [centre](splash::Object& ob) { ob.path->points.push_back(centre); });
            y += size::field + 6 + space::xs + space::sm;
        }
        const float lap = pc.speed > 0 ? curve.length / pc.speed : 0;
        {
            const ImRect cr = row("lpathlen", "Length", "Along the curve; a lap at the path's speed takes this long.");
            nameRect("obj.pathlen", cr);
            const std::string t = fmtShort(curve.length) + " m, " +
                                  (pc.speed > 0 ? fmtShort(lap) + " s a lap" : std::string("not moving")) + ", " +
                                  std::to_string(followers) + (followers == 1 ? " follower" : " followers");
            text(dl, ImVec2(cr.Min.x, centerY(f.regular, type::body, cr.Min.y, cr.Max.y)), f.regular, type::body,
                 color::textDim, t.c_str());
        }
        if (pc.points.size() < 2)
            caption("obj.pathfew", "A path needs 2 points or more: nothing rides it yet.", color::warn);
        if (pc.speed > 0 && lap * 30 * (pc.mode == splash::PathMode::PingPong ? 2 : 1) > float(splash::kPathMaxFrames))
            caption("obj.pathlong",
                    "A lap is longer than an animation plays (8191 frames, 4.5 minutes): followers moved by animation "
                    "ride faster.",
                    color::warn);
        caption("obj.pathlua",
                "Lua: Path.Start(\"" + name +
                    "\"), Path.Stop, Path.IsRunning, Path.GetProgress (percent), Path.RideCamera(\"" + name +
                    "\") and Path.StopCamera. Objects follow it with a Follow path component.",
                color::textFaint);
        static const char* const kModeNames[3] = {"once", "loop", "pingpong"};
        report("path", "path: " + name + " points " + std::to_string(pc.points.size()) + " closed " +
                           (pc.closed ? "on" : "off") + " speed " + fmtShort(pc.speed) + " mode " +
                           kModeNames[int(pc.mode)] + " autostart " + (pc.autostart ? "on" : "off") + " length " +
                           fmtShort(curve.length) + " followers " + std::to_string(followers));
        sectionEnd(top);
    } else {
        report("path", std::string());
    }
}

void followPathSection(ObjectInspector& cx) {
    auto& dl = cx.dl;
    auto& doc = cx.doc;
    auto& f = cx.f;
    auto& y = cx.y;
    auto& o = cx.o;
    auto& x0 = cx.x0;
    auto& x1 = cx.x1;
    auto& path = cx.path;
    auto& top = cx.top;
    auto& row = cx.row;
    auto& sectionEnd = cx.sectionEnd;
    auto& report = cx.report;
    auto& toggleRow = cx.toggleRow;
    auto& compSection = cx.compSection;
    auto& number = cx.number;
    if (o->followPath) {
        const splash::FollowPathComponent fp = *o->followPath;
        const std::string name = o->name;
        top = y;
        compSection("s_followpath", editor::ComponentKind::FollowPath);
        auto caption = [&](const std::string& id, const std::string& t, ImU32 col) {
            namedCaption(dl, f, x0, x1, y, id, t, col);
        };
        std::vector<std::string> paths;
        for (const splash::FlatObject& fo : splash::flatten(doc.scene()))
            if (fo.object->path && fo.object != o) paths.push_back(fo.object->name);
        {
            std::vector<std::string> labels{"None"};
            int at = fp.path.empty() ? 0 : -1;
            for (const std::string& n : paths) {
                if (n == fp.path) at = int(labels.size());
                labels.push_back(n);
            }
            std::vector<const char*> items;
            for (const std::string& l : labels) items.push_back(l.c_str());
            const std::string shown = fp.path.empty() ? std::string("None")
                                      : at < 0        ? fp.path + "  (no such path)"
                                                      : fp.path;
            const ImRect rr = row("lfollowpath", "Path", "The object with the Path component to ride.");
            nameRect("obj.followpath", rr);
            const int pick = dropdownMenu("followpath", rr, icon::move, shown.c_str(), items, at);
            if (pick >= 0 && pick != at) {
                const std::string pn = pick == 0 ? std::string() : paths[size_t(pick) - 1];
                doc.edit(path, [pn](splash::Object& ob) { ob.followPath->path = pn; });
            }
        }
        number("followspeed", "Speed", "Metres per second; 0 rides at the path's own speed.", fp.speed, "m/s",
               "followspeed", 0, 100, [](splash::Object& ob, float v) { ob.followPath->speed = v; });
        number("followoffset", "Start offset",
               "Where on the path it starts, 0 (the first point) to 1 (the end): spread several followers out.",
               fp.startOffset, "", "followoffset", 0, 1,
               [](splash::Object& ob, float v) { ob.followPath->startOffset = v; });
        toggleRow("followface", "Face along", "Turns the object to face the way it rides (about Y only).", fp.faceAlong,
                  [](splash::Object& ob) { ob.followPath->faceAlong = !ob.followPath->faceAlong; });
        const bool byAgent = bool(o->agent);
        caption("obj.followhow",
                byAgent ? "It has an Agent: on the PS1 it walks the nav regions to points along the path, at the "
                          "agent's speed unless this one is set."
                        : "On the PS1 it rides a looping animation the export bakes (64 keys a lap): Path.SetProgress "
                          "cannot jump it.",
                color::textFaint);
        if (!fp.path.empty() && std::find(paths.begin(), paths.end(), fp.path) == paths.end())
            caption("obj.followmissing", "No path named '" + fp.path + "' in this scene: it stays where it is.",
                    color::warn);
        if (!byAgent && !o->mesh)
            caption("obj.followmesh", "It has no mesh: the console has nothing to move.", color::warn);
        report("follow", "follow: " + name + " path " + (fp.path.empty() ? std::string("-") : fp.path) + " speed " +
                             fmtShort(fp.speed) + " offset " + fmtShort(fp.startOffset) + " face " +
                             (fp.faceAlong ? "on" : "off") + " by " + (byAgent ? "agent" : "animation"));
        sectionEnd(top);
    } else {
        report("follow", std::string());
    }
}

}  // namespace mainscreen
