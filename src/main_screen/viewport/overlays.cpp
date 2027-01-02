#include "main_screen/main_screen_internal.h"

namespace mainscreen {

static ImU32 overlayCol(ImU32 c, unsigned a) { return (c & 0x00ffffffu) | (a << IM_COL32_A_SHIFT); }

// What the game reads off the scene but never draws: every Room box and
// Portal opening (with its A to B arrow), every Trigger box (the
// world box the splashpack stores), every Interactable's reach as a ring on
// the ground plane through its origin, and the last export's nav regions.
// The selected object's shapes are drawn brighter; an agent's senses and an
// Audio clip's Near and Far are drawn only for it.

// Where a nav region sits: its Room's name, or with no Room objects in the
// scene its connectivity island. Scripted: "<name>", "island-k" or "none";
// else "Room <name>", "Island k" or "No room".
std::string navRoomName(const splash::ExportStats& s, const splash::ExportStats::NavRegionInfo& info, bool scripted) {
    if (info.room < 0) return scripted ? "none" : "No room";
    if (s.navIslands) return (scripted ? "island-" : "Island ") + std::to_string(info.room);
    const std::string name =
        size_t(info.room) < s.rooms.size() ? s.rooms[size_t(info.room)].name : "#" + std::to_string(info.room);
    return scripted ? name : "Room " + name;
}

// The last export's nav regions (Scene inspector, Navigation section): the
// outlines, the selected one brighter, the portal edges at floor height, and
// "R<k>" labels at the centroids. A label is an item like sceneIcon's
// markers, so clicking it selects the region and does not reach picking.
static void navOverlay(ImDrawList* dl, viewport::Ps1View& view, ImVec2 mn, ImVec2 sz, State& st,
                       const std::optional<splash::ExportResult>& res) {
    if (!st.navShow || !res || !res->ok()) return;
    const splash::ExportStats& s = res->stats;
    for (size_t i = 0; i < s.navOutlines.size(); i++) {
        const std::vector<splash::Vec3>& poly = s.navOutlines[i];
        if (poly.size() < 3) continue;
        std::vector<ImVec2> p(poly.size());
        bool ok = true;
        for (size_t k = 0; k < poly.size() && ok; k++) ok = view.project(toGl(poly[k]), mn, sz, &p[k]);
        if (!ok) continue;
        const bool hot = int(i) == st.navRegion;
        dl->AddConvexPolyFilled(p.data(), (int)p.size(), overlayCol(kind::nav, hot ? 110 : 40));
        dl->AddPolyline(p.data(), (int)p.size(), overlayCol(hot ? rgb(0xffffff) : kind::nav, hot ? 255 : 170),
                        ImDrawFlags_Closed, hot ? 2.2f : 1.2f);
    }
    // Edges the player can walk off (platform edges, walk-off zones), over
    // the outlines that share them.
    for (size_t i = 0; i < s.navOutlines.size() && i < s.navInfo.size(); i++) {
        const std::vector<splash::Vec3>& poly = s.navOutlines[i];
        const uint8_t walkoff = s.navInfo[i].walkoffEdges;
        if (!walkoff || poly.size() < 3) continue;
        for (size_t k = 0; k < poly.size() && k < 8; k++) {
            ImVec2 a, b;
            if (!(walkoff & (1u << k)) || !view.project(toGl(poly[k]), mn, sz, &a) ||
                !view.project(toGl(poly[(k + 1) % poly.size()]), mn, sz, &b))
                continue;
            dl->AddLine(a, b, overlayCol(kind::walkoff, 235), 2.6f);
        }
    }
    if (st.navPortals)
        for (const splash::ExportStats::NavRegionInfo& info : s.navInfo)
            for (const splash::ExportStats::NavPortalInfo& pt : info.portals) {
                ImVec2 a, b;
                if (!view.project(toGl(pt.a), mn, sz, &a) || !view.project(toGl(pt.b), mn, sz, &b)) continue;
                dl->AddLine(a, b, overlayCol(kNavPortal, 230), 2.0f);
            }
    if (!st.navLabels) return;
    const ImRect clip(mn, mn + sz);
    for (size_t i = 0; i < s.navInfo.size(); i++) {
        ImVec2 c;
        if (!view.project(toGl(s.navInfo[i].centroid), mn, sz, &c) || !clip.Contains(c)) continue;
        const std::string label = "R" + std::to_string(i);
        const ImVec2 ts = measure(fonts().medium, type::caption, label.c_str());
        const ImRect lr(c - ImVec2(ts.x * 0.5f + 5, 9), c + ImVec2(ts.x * 0.5f + 5, 9));
        ImGui::PushID((int)i);
        Hit h = interact("navlabel", lr);
        ImGui::PopID();
        nameRect("nav.label/" + std::to_string(i), lr);
        const bool hot = int(i) == st.navRegion;
        dl->AddRectFilled(lr.Min, lr.Max, hot ? overlayCol(kind::nav, 235) : rgb(0x0e1014, 200), 4.f);
        dl->AddRect(lr.Min, lr.Max, overlayCol(kind::nav, (unsigned)(150 + 105 * h.hover)), 4.f, 0,
                    1.f + 0.6f * h.hover);
        textCentered(dl, lr, fonts().medium, type::caption, hot ? rgb(0x0e1014) : kind::nav, label.c_str());
        if (h.clicked) st.navRegion = int(i);
    }
}

// The facing psxsplash gives an agent: yaw = atan2(m02, m00) of its rotation
// matrix (getActorRotation), forward = (sin yaw, cos yaw) on XZ.
static float agentYaw(splash::Quat q) {
    const float m00 = 1.f - 2.f * (q.y * q.y + q.z * q.z), m02 = 2.f * (q.x * q.z + q.y * q.w);
    return std::atan2(m02, m00);
}

// A selected agent's senses and patrol: the vision cone (its edge follows the
// square the console measures ranges with: max of |dx| and |dz|), the hearing
// square, and the waypoints joined in patrol order (the dots: agentMarkers).
static void agentOverlay(ImDrawList* dl, viewport::Ps1View& view, ImVec2 mn, ImVec2 sz, const splash::FlatObject& fo) {
    const splash::AgentComponent& ag = *fo.object->agent;
    const splash::Vec3 c = fo.localToWorld.position();
    const float yaw = agentYaw(fo.worldRotation);
    auto square = [](float a, float range) {
        const float s = std::sin(a), co = std::cos(a);
        return range / std::max(std::fabs(s), std::fabs(co));
    };
    if (ag.hearingRange > 0) {
        const float h = ag.hearingRange;
        const splash::Vec3 k[4] = {
            {c.x - h, c.y, c.z - h}, {c.x + h, c.y, c.z - h}, {c.x + h, c.y, c.z + h}, {c.x - h, c.y, c.z + h}};
        ImVec2 p[4];
        bool ok = true;
        for (int i = 0; i < 4 && ok; i++) ok = view.project(toGl(k[i]), mn, sz, &p[i]);
        if (ok) {
            dl->AddQuadFilled(p[0], p[1], p[2], p[3], overlayCol(kind::hearing, 22));
            dl->AddPolyline(p, 4, overlayCol(kind::hearing, 220), ImDrawFlags_Closed, 1.6f);
        }
    }
    if (ag.vision && ag.visionRange > 0) {
        const float fov = splash::clampv(ag.fov, 0.f, 360.f), half = fov * 0.5f * 3.14159265f / 180.f;
        const bool full = fov >= 359.99f;
        constexpr int kSeg = 64;
        std::vector<ImVec2> pts;
        bool ok = true;
        ImVec2 cp;
        ok = view.project(toGl(c), mn, sz, &cp);
        if (!full) pts.push_back(cp);
        for (int k = 0; k <= kSeg && ok; k++) {
            const float a = yaw - half + 2.f * half * float(k) / kSeg;
            const float r = square(a, ag.visionRange);
            ImVec2 p;
            ok = view.project(toGl(c + splash::Vec3{std::sin(a) * r, 0, std::cos(a) * r}), mn, sz, &p);
            pts.push_back(p);
        }
        if (ok && pts.size() >= 3) {
            // Filled as a fan from the centre (the shape need not be convex).
            for (size_t i = full ? 0 : 1; i + 1 < pts.size(); i++)
                dl->AddTriangleFilled(cp, pts[i], pts[i + 1], overlayCol(kind::agent, 30));
            dl->AddPolyline(pts.data(), int(pts.size()), overlayCol(kind::agent, 235), full ? 0 : ImDrawFlags_Closed,
                            1.8f);
        }
        // Facing arrow.
        ImVec2 tip;
        if (view.project(toGl(c + splash::Vec3{std::sin(yaw), 0, std::cos(yaw)} * std::min(1.0f, ag.visionRange)), mn,
                         sz, &tip) &&
            view.project(toGl(c), mn, sz, &cp))
            dl->AddLine(cp, tip, overlayCol(kind::agent, 255), 2.4f);
    }
    // Waypoints joined in patrol order and back to the first; past the 8th
    // they are left out of the export, so unjoined.
    const size_t n = ag.waypoints.size(), kept = std::min<size_t>(n, size_t(splash::kAgentMaxWaypoints));
    std::vector<ImVec2> sp(n);
    std::vector<bool> ok(n);
    for (size_t i = 0; i < n; i++) ok[i] = view.project(toGl(ag.waypoints[i]), mn, sz, &sp[i]);
    for (size_t i = 0; kept >= 2 && i < kept; i++) {
        const size_t j = (i + 1) % kept;
        if (ok[i] && ok[j]) dl->AddLine(sp[i], sp[j], overlayCol(kind::agent, 200), 1.6f);
    }
}

// The numbered waypoint dots of a selected agent, drawn over the tool gizmo
// (a waypoint at the object's own position would hide under it). Past the
// 8th they are left out of the export and drawn faint. `hot` is the one the
// mouse is over or drags.
// A path's curve (core/path.cpp, the one the export bakes), brighter while
// selected, with an arrow at its start pointing the way followers go.
static void pathOverlay(ImDrawList* dl, viewport::Ps1View& view, ImVec2 mn, ImVec2 sz, const splash::FlatObject& fo,
                        bool hot) {
    const splash::PathCurve c = splash::worldCurve(fo);
    if (c.dense.size() < 2) return;
    const ImU32 col = overlayCol(kind::path, hot ? 255 : 150);
    const float w = hot ? 2.4f : 1.5f;
    ImVec2 prev;
    bool prevOk = false;
    for (const splash::Vec3& p : c.dense) {
        ImVec2 s;
        const bool ok = view.project(toGl(p), mn, sz, &s);
        if (ok && prevOk) dl->AddLine(prev, s, col, w);
        prev = s, prevOk = ok;
    }
    if (c.length > 0) {
        ImVec2 a, b;
        const splash::Vec3 p0 = splash::curvePoint(c, 0), d = splash::curveDirection(c, 0);
        const float l = std::min(0.6f, c.length * 0.25f);
        if (view.project(toGl(p0), mn, sz, &a) && view.project(toGl(p0 + d * l), mn, sz, &b) && length(b - a) > 2) {
            const ImVec2 u = (b - a) * (1.f / length(b - a)), n(-u.y, u.x);
            dl->AddTriangleFilled(b + u * 4, b - u * 6 + n * 5, b - u * 6 - n * 5, col);
        }
    }
}

// The selected path's control points: numbered dots (vp.pathpt<i>) to drag.
void pathMarkers(ImDrawList* dl, viewport::Ps1View& view, ImVec2 mn, ImVec2 sz, const splash::FlatObject& fo, int hot) {
    Fonts& f = fonts();
    const std::vector<splash::Vec3> pts = splash::worldPoints(fo);
    for (size_t i = 0; i < pts.size(); i++) {
        ImVec2 p;
        if (!view.project(toGl(pts[i]), mn, sz, &p)) continue;
        const float rad = int(i) == hot ? 10.f : 8.f;
        nameRect("vp.pathpt" + std::to_string(i), ImRect(p - ImVec2(8, 8), p + ImVec2(8, 8)));
        dl->AddCircleFilled(p, rad, overlayCol(kind::path, 235), 20);
        dl->AddCircle(p, rad, int(i) == hot ? rgb(0xffffff) : rgb(0x0e1014, 220), 20, int(i) == hot ? 2.f : 1.2f);
        const std::string t = std::to_string(i + 1);
        dl->AddText(f.semibold, type::caption, p - measure(f.semibold, type::caption, t.c_str()) * 0.5f, rgb(0x0e1014),
                    t.c_str());
    }
}

void agentMarkers(ImDrawList* dl, viewport::Ps1View& view, ImVec2 mn, ImVec2 sz, const splash::AgentComponent& ag,
                  int hot) {
    Fonts& f = fonts();
    for (size_t i = 0; i < ag.waypoints.size(); i++) {
        ImVec2 p;
        if (!view.project(toGl(ag.waypoints[i]), mn, sz, &p)) continue;
        const bool in = i < size_t(splash::kAgentMaxWaypoints);
        const float rad = int(i) == hot ? 11.f : 9.f;
        nameRect("vp.agwp" + std::to_string(i), ImRect(p - ImVec2(9, 9), p + ImVec2(9, 9)));
        dl->AddCircleFilled(p, rad, in ? overlayCol(kind::agent, 235) : rgb(0x0e1014, 160), 20);
        dl->AddCircle(p, rad, int(i) == hot ? rgb(0xffffff) : rgb(0x0e1014, 220), 20, int(i) == hot ? 2.f : 1.2f);
        const std::string t = std::to_string(i + 1);
        dl->AddText(f.semibold, type::caption, p - measure(f.semibold, type::caption, t.c_str()) * 0.5f,
                    in ? rgb(0x0e1014) : color::textFaint, t.c_str());
    }
}

// The world bounds' corners of an object's mesh through its transform (the
// exporter's world AABB); false without a mesh with bounds.
static bool meshWorldBounds(const editor::Document& doc, const splash::FlatObject& fo, splash::Vec3* lo,
                            splash::Vec3* hi) {
    const splash::MeshComponent& mc = *fo.object->mesh;
    if (mc.mesh.empty()) return false;
    const std::optional<splash::Bounds>& lb = localBounds(doc, mc.mesh);
    if (!lb) return false;
    if (const splash::Facing facing = splash::facingOf(*fo.object); facing != splash::Facing::None) {
        splash::Vec3 corners[8];
        for (int c = 0; c < 8; c++)
            corners[c] =
                lb->center + splash::scale({c & 1 ? 1.f : -1.f, c & 2 ? 1.f : -1.f, c & 4 ? 1.f : -1.f}, lb->extents);
        const splash::Bounds b = splash::facingBounds(facing, fo.localToWorld, corners, 8);
        *lo = b.min(), *hi = b.max();
        return true;
    }
    editor::worldBox(*lb, fo.localToWorld, lo, hi);
    return true;
}

namespace {
// One GL texture per sprite sheet texture, converted as the console shows it.
struct SheetTex {
    editor::TexturePreviewer* previewer = nullptr;  // never destroyed: its worker thread is left to the process exit
    std::shared_ptr<const editor::TexturePreview> uploaded;
    unsigned tex = 0;
    int width = 0, height = 0;
};
const SheetTex* sheetTexture(const editor::Document& doc, const splash::SpriteSheet& sheet) {
    static std::map<std::string, SheetTex> cache;
    if (sheet.texture.empty()) return nullptr;
    const editor::TexturePreviewKey key{doc.projectRoot() / fromUtf8(sheet.texture),     sheet.bitDepth, true, {}, {},
                                        editor::textureSettings(doc, sheet.texture).text};
    SheetTex& t = cache[sheet.texture + "/" + std::to_string(int(sheet.bitDepth))];
    if (!t.previewer) t.previewer = new editor::TexturePreviewer;
    t.previewer->request(key);
    std::shared_ptr<const editor::TexturePreview> pv = t.previewer->latest();
    if (!pv || pv->key != key || !pv->error.empty()) return t.tex ? &t : nullptr;
    if (pv != t.uploaded) {
        t.uploaded = pv;
        if (!t.tex) glGenTextures(1, &t.tex);
        glBindTexture(GL_TEXTURE_2D, t.tex);
        glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, pv->width, pv->height, 0, GL_RGBA, GL_UNSIGNED_BYTE, pv->ps1.data());
        glBindTexture(GL_TEXTURE_2D, 0);
        t.width = pv->width;
        t.height = pv->height;
    }
    return &t;
}
}  // namespace

// The GPU's blend modes that add, for particles; 50% is the vertex alpha's work.
static void particleBlend(const ImDrawList*, const ImDrawCmd* cmd) {
    const auto blend = splash::Blend(reinterpret_cast<uintptr_t>(cmd->UserCallbackData));
    gl::glBlendEquationSeparate_(blend == splash::Blend::Subtract ? GL_FUNC_REVERSE_SUBTRACT : GL_FUNC_ADD,
                                 GL_FUNC_ADD);
    gl::glBlendFuncSeparate_(GL_SRC_ALPHA, GL_ONE, GL_ZERO, GL_ONE);
}

void particleOverlay(State& st, ImDrawList* dl, viewport::Ps1View& view, ImVec2 mn, ImVec2 sz,
                     const editor::Document& doc, const std::vector<splash::FlatObject>& shown) {
    namespace P = splash::particles;
    static std::map<std::string, ParticlePreview> previews;
    const auto ask = std::exchange(st.particleAsk, std::nullopt);
    st.particlesAsked.clear();
    const double now = ImGui::GetTime();
    const float gte = doc.scene().settings.gteScaling > 0 ? doc.scene().settings.gteScaling : 100.f;
    viewport::Vec3 right, up, fwd;
    view.basis(&right, &up, &fwd);
    const viewport::Vec3 eye = view.eye();
    struct Quad {
        float depth;
        ImVec2 p[4];
        ImVec2 uv0, uv1;
        ImU32 col;
        unsigned tex;
        splash::Blend blend;
    };
    std::vector<Quad> quads;
    std::set<std::string> seen;
    for (const splash::FlatObject& fo : shown) {
        if (!fo.activeInHierarchy || !fo.object->active || !fo.object->particles) continue;
        const splash::ParticleEmitterComponent& pe = *fo.object->particles;
        const std::string& name = fo.object->name;
        const auto& sheets = doc.scene().spriteSheets;
        const auto sit = std::find_if(sheets.begin(), sheets.end(),
                                      [&](const splash::SpriteSheet& s) { return s.name == pe.sheet; });
        ImVec2 origin;
        if (view.project(toGl(fo.localToWorld.position()), mn, sz, &origin))
            nameRect("vp.particles." + name, ImRect(origin - ImVec2(6, 6), origin + ImVec2(6, 6)));
        if (sit == sheets.end() || sit->cellW < 1 || sit->cellH < 1) continue;
        const bool pressed = ask && ask->first == name;
        if (const auto it = previews.find(name);
            !st.particles && !pressed && (it == previews.end() || !it->second.asked))
            continue;
        const splash::SpriteAnim* anim = nullptr;
        for (const splash::SpriteAnim& a : sit->anims)
            if (a.name == pe.anim) anim = &a;
        // The record as exported (world position, no followed object), played.
        P::Record r = P::particleRecord(name, pe, fo.localToWorld, gte, 0, P::kNoAnim, P::kNoObject);
        // An emitter with a track in the sequence the timeline previews shows
        // what its keys have done to it by the scrub head.
        const auto commands = view.preview().particles.find(name);
        std::string key = splash::writeObjectsText({*fo.object});
        for (int32_t v : r.pos) key += "/" + std::to_string(v);
        key += "/" + std::to_string(gte);
        seen.insert(name);
        ParticlePreview& pv = previews[name];
        if (pv.key != key) {
            // Edited while a button has it playing, it plays on from the start.
            const bool asked = pv.asked && pv.state.playing;
            pv = ParticlePreview{};
            pv.key = key;
            pv.start = now;
            pv.asked = asked;
            r.flags = uint8_t(st.particles || asked ? r.flags | P::kFlagAutoplay : r.flags & ~P::kFlagAutoplay);
            pv.state = P::simulate(r, 0);
        }
        if (pressed) {
            using Ask = State::ParticleAsk;
            if (ask->second == Ask::Play) {
                pv.state.head = pv.state.count = 0;
                P::play(r, pv.state);
            } else if (ask->second == Ask::Stop) {
                pv.state.playing = false;
            } else {
                for (int i = 0; i < pe.burst && pv.state.count < r.maxParticles; i++) P::spawn(r, pv.state);
            }
            if (ask->second != Ask::Stop) pv.asked = true;
            pv.idleSince = -1;
        }
        if (pv.asked && !pv.state.playing && pv.state.count == 0) pv.asked = false;
        if (pv.asked && pv.state.playing) st.particlesAsked.insert(name);
        const bool driven = commands != view.preview().particles.end() && !pv.asked;
        if (driven) {
            // On from the last frame while it plays, from the start when it goes back.
            P::Record own = r;
            own.flags = uint8_t(pe.autoplay ? own.flags | P::kFlagAutoplay : own.flags & ~P::kFlagAutoplay);
            const int frame = view.preview().frame;
            if (pv.posedFrame < 0 || frame < pv.posedFrame || pv.posedBy != commands->second) {
                pv.posed = P::simulate(own, 0);
                pv.posedFrame = -1;
                pv.posedBy = commands->second;
            }
            P::runCommands(own, pv.posedBy, pv.posed, pv.posedFrame, frame);
            pv.posedFrame = frame;
            scriptLine(("particles." + name).c_str(), "particle preview: " + name + " frame " + std::to_string(frame) +
                                                          " live " + std::to_string(pv.posed.count));
        }
        const int want = int((now - pv.start) * P::kTicksPerSecond);
        // At most two seconds of catching up a frame (a long stall jumps).
        for (int steps = 0; pv.ticks < want && steps < 120; steps++, pv.ticks++) P::tick(r, pv.state);
        if (pv.ticks < want) pv.start = now - double(pv.ticks) / P::kTicksPerSecond;
        if (st.particles && !pv.state.playing && pv.state.count == 0) {
            if (pv.idleSince < 0)
                pv.idleSince = now;
            else if (now - pv.idleSince > 0.5) {
                P::play(r, pv.state);
                pv.idleSince = -1;
            }
        }
        const SheetTex* st = sheetTexture(doc, *sit);
        const int cols = st && st->width >= sit->cellW ? st->width / sit->cellW : 1;
        ImRect box(ImVec2(FLT_MAX, FLT_MAX), ImVec2(-FLT_MAX, -FLT_MAX));
        int drawn = 0;
        const P::State& state = driven ? pv.posed : pv.state;
        uint32_t slot = state.head;
        for (uint16_t k = 0; k < state.count; k++, slot = slot + 1 >= r.maxParticles ? 0 : slot + 1) {
            const P::Particle& p = state.particles[slot];
            const int width = P::sizeAt(r, p.age);
            if (width == 0) continue;
            const float wM = float(width) * gte / 4096.f, hM = wM * float(sit->cellH) / float(sit->cellW);
            const viewport::Vec3 rx{right.x * wM * 0.5f, right.y * wM * 0.5f, right.z * wM * 0.5f};
            const viewport::Vec3 uy{up.x * hM * 0.5f, up.y * hM * 0.5f, up.z * hM * 0.5f};
            const float s = gte / 16777216.f;
            const splash::Vec3 wpos{float(p.pos[0]) * s, -float(p.pos[1]) * s, float(p.pos[2]) * s};
            const viewport::Vec3 c = toGl(wpos);
            const viewport::Vec3 corners[4] = {{c.x - rx.x + uy.x, c.y - rx.y + uy.y, c.z - rx.z + uy.z},
                                               {c.x + rx.x + uy.x, c.y + rx.y + uy.y, c.z + rx.z + uy.z},
                                               {c.x + rx.x - uy.x, c.y + rx.y - uy.y, c.z + rx.z - uy.z},
                                               {c.x - rx.x - uy.x, c.y - rx.y - uy.y, c.z - rx.z - uy.z}};
            Quad q;
            bool ok = true;
            for (int i = 0; i < 4 && ok; i++) ok = view.project(corners[i], mn, sz, &q.p[i]);
            if (!ok) continue;
            q.depth = (c.x - eye.x) * fwd.x + (c.y - eye.y) * fwd.y + (c.z - eye.z) * fwd.z;
            const int cell = anim ? P::animCell(uint8_t(anim->firstFrame), uint8_t(anim->frameCount),
                                                uint8_t(anim->frameDuration), anim->loop, p.age)
                                  : pe.cell;
            if (st && st->width > 0 && st->height > 0) {
                const float u = float((cell % cols) * sit->cellW), v = float((cell / cols) * sit->cellH);
                q.uv0 = ImVec2(u / st->width, v / st->height);
                q.uv1 = ImVec2((u + sit->cellW) / st->width, (v + sit->cellH) / st->height);
                q.tex = st->tex;
            } else {
                q.tex = 0;
            }
            auto ch = [&](uint8_t a, uint8_t b) { return std::min(255, 2 * int(P::colorAt(a, b, p.age, r.lifetime))); };
            q.col = IM_COL32(ch(r.startColor[0], r.endColor[0]), ch(r.startColor[1], r.endColor[1]),
                             ch(r.startColor[2], r.endColor[2]),
                             pe.blend == splash::Blend::Half         ? 128
                             : pe.blend == splash::Blend::AddQuarter ? 64
                                                                     : 255);
            q.blend = pe.blend;
            for (const ImVec2& pt : q.p) box.Add(pt);
            quads.push_back(q);
            drawn++;
        }
        if (drawn) nameRect("vp.ptbox." + name, box);
        if (!driven && !pv.reported && pv.ticks >= 120) {
            pv.reported = true;
            scriptLine(nullptr, "particle preview: " + name + " tick 120 live " + std::to_string(pv.state.count) +
                                    " drawn " + std::to_string(drawn));
        }
    }
    for (auto it = previews.begin(); it != previews.end();)
        it = seen.count(it->first) ? std::next(it) : previews.erase(it);
    std::stable_sort(quads.begin(), quads.end(), [](const Quad& a, const Quad& b) { return a.depth > b.depth; });
    // Runs of one texture go under one filter switch (one draw call).
    for (size_t i = 0; i < quads.size();) {
        size_t j = i;
        while (j < quads.size() && quads[j].tex == quads[i].tex && quads[j].blend == quads[i].blend) j++;
        const bool adds = quads[i].blend != splash::Blend::Opaque && quads[i].blend != splash::Blend::Half;
        if (adds) dl->AddCallback(particleBlend, reinterpret_cast<void*>(uintptr_t(quads[i].blend)));
        if (quads[i].tex) {
            ui::addTextureImages(dl, [&] {
                for (size_t k = i; k < j; k++) {
                    const Quad& q = quads[k];
                    dl->AddImageQuad((ImTextureID)(intptr_t)q.tex, q.p[0], q.p[1], q.p[2], q.p[3], q.uv0,
                                     ImVec2(q.uv1.x, q.uv0.y), q.uv1, ImVec2(q.uv0.x, q.uv1.y), q.col);
                }
            });
        } else {
            for (size_t k = i; k < j; k++)
                dl->AddQuadFilled(quads[k].p[0], quads[k].p[1], quads[k].p[2], quads[k].p[3], quads[k].col);
        }
        if (adds) dl->AddCallback(ImDrawCallback_ResetRenderState, nullptr);
        i = j;
    }
}

// Every shadow as the console draws it (core/shadow.hh). A blob: a fan of eight
// triangles on the last export's nav floor, else under the object's bounds
// and kept to the footprint of the object it stands on (the exported objects'
// world bounds, the caster's own left out), shrinking and fading with height.
// A silhouette: how the object's drawn triangles fall on that floor.
SceneShadows sceneShadows(const editor::Document& doc, const std::vector<splash::FlatObject>& shown,
                          const std::optional<splash::ExportResult>& res) {
    static const std::vector<std::vector<splash::Vec3>> noOutlines;
    static const std::vector<splash::ExportStats::NavRegionInfo> noInfo;
    const bool nav = res && res->ok();
    const std::vector<std::vector<splash::Vec3>>& outlines = nav ? res->stats.navOutlines : noOutlines;
    const std::vector<splash::ExportStats::NavRegionInfo>& info = nav ? res->stats.navInfo : noInfo;
    auto exported = [](const splash::FlatObject& fo) {
        return fo.activeInHierarchy && fo.object->loadsActive() && fo.object->mesh && !fo.object->mesh->hidden;
    };
    SceneShadows out;
    std::vector<splash::shadow::ShadowLamp> lamps;
    splash::shadow::Slopes sun;
    bool lightsRead = false;
    std::vector<std::pair<const splash::Object*, splash::shadow::SupportBox>> boxes;
    bool boxesBuilt = false;
    const float gte = doc.scene().settings.gteScaling > 0 ? doc.scene().settings.gteScaling : 100.f;
    for (size_t oi = 0; oi < shown.size(); oi++) {
        const splash::FlatObject& fo = shown[oi];
        if (!exported(fo)) continue;
        const splash::MeshComponent& mc = *fo.object->mesh;
        if (mc.shadow == splash::ShadowMode::Off) continue;
        // The world bounds, as the exporter's world AABB.
        const splash::Vec3 pos = fo.localToWorld.position();
        splash::Vec3 lo = pos, hi = pos;
        if (!meshWorldBounds(doc, fo, &lo, &hi)) lo = hi = pos;
        if (mc.shadow == splash::ShadowMode::Silhouette) {
            if (!lightsRead) {
                lightsRead = true;
                sun = splash::shadow::sunSlopes(shown);
                size_t runtime = 0;
                for (const splash::FlatObject& l : shown)
                    if (l.object->light && l.activeInHierarchy && l.object->light->runtime &&
                        runtime++ < splash::shadow::kMaxLamps && l.object->light->enabled)
                        lamps.push_back({l.worldPosition, l.object->light->range, l.object->light->intensity});
            }
            out.silhouettes.push_back(
                {fo.object, oi,
                 splash::shadow::silhouetteFor(pos, lo.y, hi.y,
                                               splash::shadow::silhouetteEdgeFade(hi.x - lo.x, hi.z - lo.z),
                                               mc.shadowDarkness, outlines, info, lamps, sun)});
            continue;
        }
        if (!boxesBuilt) {
            boxesBuilt = true;
            for (const splash::FlatObject& so : shown) {
                splash::Vec3 lo, hi;
                if (exported(so) && meshWorldBounds(doc, so, &lo, &hi))
                    boxes.push_back({so.object, {lo.x, hi.x, lo.z, hi.z, hi.y}});
            }
        }
        std::vector<splash::shadow::SupportBox> supports;
        for (const auto& [o, box] : boxes)
            if (o != fo.object) supports.push_back(box);
        out.blobs.push_back(
            {fo.object, splash::shadow::blobFor(pos, lo.y, hi.y, mc.shadowSize, mc.shadowDarkness, outlines, info,
                                                supports, splash::shadow::supportTolerance(gte))});
    }
    return out;
}

// The scene view draws them (Ps1View::setBlobs, setSilhouettes). Scripted tests get one
// "shadow preview:" line per blob and its screen box as vp.shadow.<name>.
void shadowReport(viewport::Ps1View& view, ImVec2 mn, ImVec2 sz, const SceneShadows& shadows) {
    std::string lines;
    for (const SceneSilhouette& ss : shadows.silhouettes) {
        const splash::shadow::Silhouette& s = ss.shadow;
        lines += "shadow preview: " + ss.object->name + " silhouette floor " +
                 (s.floor.region >= 0 ? "R" + std::to_string(s.floor.region) : std::string("bounds")) + " height " +
                 fmtFixed(s.floor.height) + " light " + fmtFixed(s.light.x) + " " + fmtFixed(s.light.z) + " darkness " +
                 std::to_string(int(std::lround(s.darkness * 255))) + (s.visible ? "" : " hidden") + "\n";
    }
    for (const SceneBlob& sb : shadows.blobs) {
        const splash::shadow::Blob& b = sb.blob;
        lines += "shadow preview: " + sb.object->name + " floor " +
                 (b.region >= 0 ? "R" + std::to_string(b.region) : std::string("bounds")) + " height " +
                 fmtFixed(b.height) + " radius " + fmtFixed(b.radius) + " darkness " +
                 std::to_string(int(std::lround(b.darkness * 255))) + "\n";
        if (!b.visible || !namedRectsOn()) continue;
        ImVec2 lo, hi;
        bool ok = view.project(toGl(b.centre), mn, sz, &lo);
        hi = lo;
        for (int k = 0; k < splash::shadow::kRimVerts && ok; k++) {
            ImVec2 p;
            ok = view.project(toGl(b.rim[size_t(k)]), mn, sz, &p);
            lo = ImMin(lo, p), hi = ImMax(hi, p);
        }
        if (ok) nameRect("vp.shadow." + sb.object->name, ImRect(lo, hi));
    }
    static std::string reported;
    if (namedRectsOn() && ImGui::GetFrameCount() > 1 && lines != reported) {
        reported = lines;
        std::printf("%s", lines.c_str());
        std::fflush(stdout);
    }
}

// A circle around c: `u` and `v` are its two radii as vectors.
static void ringOutline(ImDrawList* dl, viewport::Ps1View& view, ImVec2 mn, ImVec2 sz, splash::Vec3 c, splash::Vec3 u,
                        splash::Vec3 v, ImU32 col, float thick) {
    constexpr int kSeg = 48;
    ImVec2 p[kSeg];
    bool ok[kSeg];
    for (int k = 0; k < kSeg; k++) {
        const float a = 6.2831853f * k / kSeg;
        ok[k] = view.project(toGl(c + u * std::cos(a) + v * std::sin(a)), mn, sz, &p[k]);
    }
    for (int k = 0; k < kSeg; k++)
        if (ok[k] && ok[(k + 1) % kSeg]) dl->AddLine(p[k], p[(k + 1) % kSeg], col, thick);
}

void sceneOverlays(const editor::Document& doc, ImDrawList* dl, viewport::Ps1View& view, ImVec2 mn, ImVec2 sz,
                   const std::vector<splash::FlatObject>& flats, const std::vector<splash::FlatObject>& shown,
                   const splash::Object* sel, const std::optional<splash::ExportResult>& res, State& st) {
    navOverlay(dl, view, mn, sz, st, res);
    // The Rooms a portal can join: the exported ones, as the exporter picks them.
    std::vector<const splash::FlatObject*> rooms;
    for (const splash::FlatObject& fo : shown)
        if (fo.activeInHierarchy && fo.object->active && fo.object->room) rooms.push_back(&fo);
    for (size_t i = 0; i < flats.size() && i < shown.size(); ++i) {
        const splash::FlatObject& fo = shown[i];
        const bool hot = flats[i].object == sel;
        // A hidden mesh, which the view does not draw: the box it collides with.
        if (fo.object->mesh && fo.object->mesh->hidden && fo.activeInHierarchy) {
            splash::Vec3 lo, hi;
            if (meshWorldBounds(doc, fo, &lo, &hi))
                selectionOutline(dl, view, mn, sz, toGl(lo), toGl(hi),
                                 overlayCol(fo.object->collider ? kind::collider : kind::mesh, hot ? 255 : 170),
                                 hot ? 2.0f : 1.5f);
        }
        if (fo.object->room) {
            splash::Vec3 lo, hi;
            splash::roomWorldBox(fo, &lo, &hi);
            selectionOutline(dl, view, mn, sz, toGl(lo), toGl(hi), overlayCol(kind::room, hot ? 255 : 190),
                             hot ? 2.0f : 1.5f);
        }
        if (fo.object->portal) {
            // The opening, and once both rooms resolve an arrow along the
            // normal the splashpack stores: from Room A into Room B.
            const splash::PortalComponent& pc = *fo.object->portal;
            const int a = splash::portalRoomIndex(rooms, pc.roomA), b = splash::portalRoomIndex(rooms, pc.roomB);
            const bool linked = a >= 0 && b >= 0 && a != b;
            const splash::PortalFrame pf = linked ? splash::portalFrameAtoB(fo, *rooms[size_t(a)], *rooms[size_t(b)])
                                                  : splash::portalWorldFrame(fo);
            const ImU32 col = overlayCol(kind::portal, hot ? 255 : 210);
            const float w = hot ? 2.0f : 1.5f;
            ImVec2 c[4];
            bool ok = true;
            const float sx[4] = {-1, 1, 1, -1}, sy[4] = {-1, -1, 1, 1};
            for (int k = 0; k < 4 && ok; k++)
                ok = view.project(toGl(pf.center + pf.right * (pf.halfW * sx[k]) + pf.up * (pf.halfH * sy[k])), mn, sz,
                                  &c[k]);
            if (ok) {
                dl->AddConvexPolyFilled(c, 4, overlayCol(kind::portal, hot ? 60 : 35));
                dl->AddPolyline(c, 4, col, ImDrawFlags_Closed, w);
            }
            if (linked) {
                const float len = std::clamp(std::max(pf.halfW, pf.halfH), 0.5f, 2.0f),
                            head = std::min(0.3f, len * 0.3f);
                const splash::Vec3 tip = pf.center + pf.normal * len;
                ImVec2 p0, p1, h0, h1;
                if (view.project(toGl(pf.center), mn, sz, &p0) && view.project(toGl(tip), mn, sz, &p1)) {
                    dl->AddLine(p0, p1, col, w + 0.5f);
                    if (view.project(toGl(tip - pf.normal * head + pf.up * head), mn, sz, &h0))
                        dl->AddLine(p1, h0, col, w + 0.5f);
                    if (view.project(toGl(tip - pf.normal * head - pf.up * head), mn, sz, &h1))
                        dl->AddLine(p1, h1, col, w + 0.5f);
                    if (view.project(toGl(tip - pf.normal * head + pf.right * head), mn, sz, &h0))
                        dl->AddLine(p1, h0, col, w + 0.5f);
                    if (view.project(toGl(tip - pf.normal * head - pf.right * head), mn, sz, &h1))
                        dl->AddLine(p1, h1, col, w + 0.5f);
                }
                // Which side is which: A behind the opening, B past the arrow's tip.
                Fonts& f = fonts();
                ImVec2 la, lb;
                if (view.project(toGl(pf.center - pf.normal * 0.35f + pf.up * 0.6f), mn, sz, &la))
                    dl->AddText(f.semibold, type::body, la - measure(f.semibold, type::body, "A") * 0.5f, col, "A");
                if (view.project(toGl(tip + pf.normal * 0.2f + pf.up * 0.3f), mn, sz, &lb))
                    dl->AddText(f.semibold, type::body, lb - measure(f.semibold, type::body, "B") * 0.5f, col, "B");
            }
        }
        // A Trigger's or Hit box's shape in its world bounds.
        auto shapeOutline = [&](splash::TriggerShape shape, const splash::Vec3& lo, const splash::Vec3& hi,
                                ImU32 base) {
            const ImU32 col = overlayCol(base, hot ? 255 : 200);
            const float thick = hot ? 2.0f : 1.5f;
            const splash::Vec3 c = (lo + hi) * 0.5f, h = (hi - lo) * 0.5f;
            const splash::Vec3 x{h.x, 0, 0}, yy{0, h.y, 0}, z{0, 0, h.z};
            switch (shape) {
                case splash::TriggerShape::Box:
                    selectionOutline(dl, view, mn, sz, toGl(lo), toGl(hi), col, thick);
                    break;
                case splash::TriggerShape::Sphere:
                    ringOutline(dl, view, mn, sz, c, x, z, col, thick);
                    ringOutline(dl, view, mn, sz, c, x, yy, col, thick);
                    ringOutline(dl, view, mn, sz, c, z, yy, col, thick);
                    break;
                case splash::TriggerShape::Cylinder:
                    ringOutline(dl, view, mn, sz, c - yy, x, z, col, thick);
                    ringOutline(dl, view, mn, sz, c + yy, x, z, col, thick);
                    for (const splash::Vec3& side : {x, x * -1.0f, z, z * -1.0f}) {
                        ImVec2 a, b;
                        if (view.project(toGl(c + side - yy), mn, sz, &a) &&
                            view.project(toGl(c + side + yy), mn, sz, &b))
                            dl->AddLine(a, b, col, thick);
                    }
                    break;
            }
        };
        if (fo.object->trigger) {
            splash::Vec3 lo, hi;
            splash::triggerWorldBox(fo, &lo, &hi);
            shapeOutline(fo.object->trigger->shape, lo, hi, kind::trigger);
        }
        if (fo.object->hitBox) {
            splash::Vec3 lo, hi;
            splash::hitBoxWorldBox(fo, &lo, &hi);
            shapeOutline(fo.object->hitBox->shape, lo, hi, kind::hitBox);
        }
        if (fo.object->walkoff) {
            splash::Vec3 lo, hi;
            splash::walkoffWorldBox(fo, &lo, &hi);
            selectionOutline(dl, view, mn, sz, toGl(lo), toGl(hi), overlayCol(kind::walkoff, hot ? 255 : 200),
                             hot ? 2.0f : 1.5f);
        }
        if (fo.object->interactable && fo.object->interactable->radius > 0) {
            const splash::Vec3 c = fo.localToWorld.position();
            const float rad = fo.object->interactable->radius;
            const ImU32 col = overlayCol(kind::interact, hot ? 255 : 210);
            splash::Vec3 lo, hi;
            if (fo.object->interactable->box && fo.object->mesh && meshWorldBounds(doc, fo, &lo, &hi)) {
                const splash::Vec3 grow{rad, rad, rad};
                selectionOutline(dl, view, mn, sz, toGl(lo - grow), toGl(hi + grow), col, hot ? 2.0f : 1.5f);
            } else {
                ringOutline(dl, view, mn, sz, c, {rad, 0, 0}, {0, 0, rad}, col, hot ? 2.0f : 1.5f);
            }
        }
        // Where a sound is at full volume and where it ends, only while it is selected.
        if (fo.object->audio && hot) {
            const splash::Vec3 c = fo.localToWorld.position();
            const float nearR = fo.object->audio->nearDistance, farR = fo.object->audio->farDistance;
            ringOutline(dl, view, mn, sz, c, {nearR, 0, 0}, {0, 0, nearR}, overlayCol(kind::audio, 255), 2.0f);
            ringOutline(dl, view, mn, sz, c, {farR, 0, 0}, {0, 0, farR}, overlayCol(kind::audio, 170), 1.5f);
        }
        // An agent's senses and patrol only while it is selected (they cover a lot).
        if (fo.object->agent && hot) agentOverlay(dl, view, mn, sz, fo);
        if (fo.object->path) pathOverlay(dl, view, mn, sz, fo, hot);
    }
}

}  // namespace mainscreen
