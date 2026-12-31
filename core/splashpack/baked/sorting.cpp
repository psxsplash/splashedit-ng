#include "navpoints.hh"
#include "sortcheck.hh"
#include "splashpack/baked/stages.hh"

namespace splash {

namespace splashpack_detail {

namespace baked_export {

namespace {

using sortcheck::View;

// About this many places to stand, each looked around from.
constexpr int kStandPoints = 48;
constexpr int kYaws = 8;
// Triangles gone through at most, over all poses (0.05 to 0.2 us each on a
// desktop, by how many are on screen). A bigger scene gets fewer poses.
constexpr size_t kMaxDrawn = 2'500'000, kMinPoses = 16;

Vec3 toGte(const Vec3& p, float gte) { return p * (4096.f / gte); }

// The exported triangles, placed as the engine places them.
std::vector<sortcheck::Tri> worldTriangles(const std::vector<ExpObject>& exporters, float gte,
                                           std::vector<uint32_t>& firstTri) {
    std::vector<sortcheck::Tri> out;
    for (size_t i = 0; i < exporters.size(); i++) {
        const ExpObject& e = exporters[i];
        firstTri.push_back(uint32_t(out.size()));
        if (!e.obj->active) continue;
        const Vec3 at = toGte(e.flat->worldPosition, gte);
        const bool faces = facingOf(*e.obj) != Facing::None;
        for (const PsxTri& t : e.tris) {
            // What is behind a hole in a cutout texture shows through it, and
            // where the holes are is not looked at: left out.
            const bool cutout = t.textureIndex >= 0 && e.finalTextures[size_t(t.textureIndex)]->cutout;
            sortcheck::Tri& o = out.emplace_back();
            for (int k = 0; k < 3; k++)
                o.v[k] = at + rotate(e.flat->worldRotation, {float(t.v[k].vx), -float(t.v[k].vy), float(t.v[k].vz)});
            o.object = uint32_t(i);
            o.decal = t.decal;
            // A spawn pool's copies are not where the scene has the object, and one
            // that turns with the camera does not stand still.
            if (cutout || faces || isLodVersion(*e.obj) || e.obj->spawnPool > 0 || (e.obj->mesh && e.obj->mesh->hidden))
                o.v[1] = o.v[2] = o.v[0];  // kept, empty, for the indices
        }
    }
    firstTri.push_back(uint32_t(out.size()));
    return out;
}

int firstKey(const CutsceneTrack& t) {
    int first = t.keyframes.front().frame;
    for (const Keyframe& k : t.keyframes) first = std::min(first, k.frame);
    return first;
}

// A camera track at `frame`, at or after its first key, as the cutscene
// player has it: the later key's curve, and angles the short way round.
Vec3 trackAt(const CutsceneTrack& t, int frame) {
    const Keyframe *a = nullptr, *b = nullptr;
    for (const Keyframe& k : t.keyframes) {
        if (k.frame <= frame && (!a || k.frame >= a->frame)) a = &k;
        if (k.frame > frame && (!b || k.frame < b->frame)) b = &k;
    }
    const Vec3 p{a->value[0], a->value[1], a->value[2]};
    if (!b) return p;
    float s = float(frame - a->frame) / float(b->frame - a->frame);
    switch (b->interp) {
        case Interp::Linear:
            break;
        case Interp::Step:
            s = 0;
            break;
        case Interp::EaseIn:
            s = s * s;
            break;
        case Interp::EaseOut:
            s = s * (2 - s);
            break;
        case Interp::EaseInOut:
            s = s * s * (3 - 2 * s);
            break;
    }
    Vec3 d = Vec3{b->value[0], b->value[1], b->value[2]} - p;
    if (t.type == TrackType::CameraRotation) {
        auto shortWay = [](float v) { return v - 360.f * std::floor((v + 180.f) / 360.f); };
        d = {shortWay(d.x), shortWay(d.y), shortWay(d.z)};
    }
    return p + d * s;
}

// Where the camera can be: the player's eye over the nav floor, level and
// looking down a little, and each key of a cutscene's camera.
struct Pose {
    View view;
    bool cutscene = false;
};
std::vector<Pose> cameraViews(const BakedExport& bk, size_t triangles) {
    std::vector<Pose> views;
    const float gte = bk.gte;
    const float up = bk.playerHeight * 4096.f / gte;
    const size_t poses =
        std::clamp<size_t>(kMaxDrawn / std::max<size_t>(triangles, 1), kMinPoses, size_t(kStandPoints * kYaws * 2));
    std::vector<Vec3> eyes;
    std::vector<NavPoint> stand;
    // A scene that starts on a Fixed camera is not seen from the player's eye,
    // and what that camera sees is baked in the right order.
    const bool fixedCamera =
        std::any_of(bk.backgrounds.begin(), bk.backgrounds.end(), [](const BgOut& b) { return b.showAtStart; });
    if ((bk.playerObj || bk.navObj) && !fixedCamera) {
        eyes.push_back(toGte(bk.playerPos, gte));
        stand = navPoints(bk.res.stats, int(poses / (kYaws * 2)));
    }
    // More regions than poses: every n-th of them.
    const size_t keep = std::max<size_t>(1, poses / (kYaws * 2)), step = (stand.size() + keep - 1) / keep;
    for (size_t i = 0; i < stand.size(); i += std::max<size_t>(step, 1))
        eyes.push_back(toGte(stand[i].at, gte) + Vec3{0, up, 0});
    constexpr float kTurn = 6.2831853f;
    const float sceneH = float(bk.scene.settings.projectionH);
    for (const Vec3& e : eyes)
        for (int y = 0; y < kYaws; y++)
            for (float pitch : {0.f, kTurn / 16}) views.push_back({{e, kTurn * float(y) / kYaws, pitch, sceneH}});
    for (const Cutscene& c : bk.scene.cutscenes) {
        const CutsceneTrack *pos = nullptr, *rot = nullptr, *lens = nullptr;
        for (const CutsceneTrack& t : c.tracks) {
            if (t.keyframes.empty()) continue;
            if (t.type == TrackType::CameraPosition) pos = &t;
            if (t.type == TrackType::CameraRotation) rot = &t;
            if (t.type == TrackType::CameraH) lens = &t;
        }
        if (!pos || !rot) continue;  // the rest of the pose is wherever the player left the camera
        const int from = std::max(firstKey(*pos), firstKey(*rot));  // before, it comes from there too
        std::set<int> frames;
        for (const CutsceneTrack* t : {pos, rot})
            for (const Keyframe& k : t->keyframes)
                if (k.frame >= from) frames.insert(k.frame);
        for (int f : frames) {
            const Vec3 r = trackAt(*rot, f) * (kTurn / 360.f);
            View v{toGte(trackAt(*pos, f), gte), r.y, r.x, sceneH};
            if (lens && f >= firstKey(*lens)) v.h = std::clamp(trackAt(*lens, f).x, 1.f, 1024.f);
            views.push_back({v, true});
        }
    }
    if (views.size() > poses) {
        std::vector<Pose> kept;
        for (size_t i = 0; i < poses; i++) kept.push_back(views[i * views.size() / poses]);
        views = std::move(kept);
    }
    return views;
}

// The rooms psxsplash draws from `view`: the one the camera is in and those
// seen through portals (Renderer::RenderWithRooms), as the scene starts.
struct RoomSight {
    const RoomSet& rs;
    float gte;
    View view;
    std::vector<bool> seen;

    void look(size_t room, float x0, float y0, float x1, float y1, int depth) {
        if (seen[room]) return;
        seen[room] = true;
        if (depth == 0) return;
        const float cy = std::cos(view.yaw), sy = std::sin(view.yaw), cp = std::cos(view.pitch),
                    sp = std::sin(view.pitch);
        const Vec3 right{cy, 0, -sy}, fwd{sy * cp, -sp, cy * cp}, up{sy * sp, cp, cy * sp};
        const RoomOut& r = rs.rooms[room];
        for (uint32_t i = 0; i < r.portalRefCount; i++) {
            const RoomPortalRef& ref = rs.portalRefs[r.firstPortalRef + i];
            const PortalFrame& f = rs.portals[ref.portalIndex].frame;
            // Seen from behind by more than a quarter unit: facing away.
            const float side = dot(toGte(f.center, gte) - view.eye, f.normal);
            if (rs.portals[ref.portalIndex].roomA == room ? side < -1024 : side > 1024) continue;
            float a0 = 1e9f, b0 = 1e9f, a1 = -1e9f, b1 = -1e9f;
            int behind = 0;
            for (int c = 0; c < 4; c++) {
                const Vec3 w =
                    f.center + f.right * ((c & 1 ? 1.f : -1.f) * f.halfW) + f.up * ((c & 2 ? 1.f : -1.f) * f.halfH);
                const Vec3 d = toGte(w, gte) - view.eye;
                const float z = dot(fwd, d);
                if (z <= 1) {
                    behind++;
                    continue;
                }
                const float x = dot(right, d) / z, y = -dot(up, d) / z;
                a0 = std::min(a0, x), a1 = std::max(a1, x), b0 = std::min(b0, y), b1 = std::max(b1, y);
            }
            if (behind == 4) continue;
            if (behind) a0 = b0 = -1e9f, a1 = b1 = 1e9f;
            a0 = std::max(a0, x0), a1 = std::min(a1, x1), b0 = std::max(b0, y0), b1 = std::min(b1, y1);
            if (rs.rooms[ref.otherRoom].start == RoomStart::Hidden) continue;
            if (a0 < a1 && b0 < b1) look(ref.otherRoom, a0, b0, a1, b1, depth - 1);
        }
    }
};

std::vector<uint32_t> visibleThroughRooms(const RoomSet& rs, const ExportStats& st, const Pose& pose, float gte,
                                          const std::vector<uint32_t>& firstTri) {
    const View& v = pose.view;
    RoomSight s{rs, gte, v, std::vector<bool>(rs.rooms.size(), false)};
    const Vec3 at = v.eye * (gte / 4096.f);
    // The room of the nav region under the player, or under a cutscene's
    // camera (SceneManager::GameTick); with none, the smallest room around the
    // camera, with a margin (roommath::roomContaining).
    size_t room = rs.rooms.size();
    if (const int r = navRegionUnder(st, at.x, at.z, pose.cutscene ? 1e9f : at.y);
        r >= 0 && st.navInfo[size_t(r)].room >= 0)
        room = size_t(st.navInfo[size_t(r)].room);
    const bool walked = room < rs.rooms.size();
    float least = 0;
    for (size_t r = 0; !walked && r < rs.realRooms(); r++) {
        const RoomOut& o = rs.rooms[r];
        const float m = 0.5f * gte;
        if (at.x < o.min.x - m || at.x > o.max.x + m || at.y < o.min.y - m || at.y > o.max.y + m ||
            at.z < o.min.z - m || at.z > o.max.z + m)
            continue;
        const Vec3 d = o.max - o.min;
        const float area = d.x * d.y + d.y * d.z + d.x * d.z;
        if (room == rs.rooms.size() || area < least) room = r, least = area;
    }
    if (room < rs.rooms.size()) s.look(room, -160.f / v.h, -120.f / v.h, 160.f / v.h, 120.f / v.h, 8);
    s.seen.back() = true;  // the triangles in no room are always drawn
    for (size_t r = 0; r < rs.realRooms(); r++)
        if (rs.rooms[r].start != RoomStart::Portals) s.seen[r] = rs.rooms[r].start == RoomStart::Always;
    std::vector<uint32_t> out;
    for (size_t r = 0; r < rs.rooms.size(); r++)
        if (s.seen[r])
            for (uint32_t i = 0; i < rs.rooms[r].triRefCount; i++) {
                const TriangleRef& t = rs.refs[rs.rooms[r].firstTriRef + i];
                out.push_back(firstTri[t.objectIndex] + t.triangleIndex);
            }
    std::sort(out.begin(), out.end());
    out.erase(std::unique(out.begin(), out.end()), out.end());
    return out;
}

// Objects closer than this touch, they do not cross. World units.
constexpr float kTouch = 0.02f;
// The part of the screen a wrong pair takes before it is worth a warning. A
// building standing in uneven ground crosses it everywhere and gets well under
// one percent wrong; a prop sunk through the floor three or four.
constexpr float kCrossShare = 0.01f, kLongShare = 0.03f;
// From here on it is a warning however short the front triangle is.
constexpr float kBlatantShare = 0.1f;
constexpr size_t kMaxSortWarnings = 5;

// Warnings for the pairs worth fixing, worst first, one per two names.
void warnSorting(BakedExport& bk, const std::vector<sortcheck::Pair>& pairs, const std::vector<sortcheck::Tri>& tris,
                 const std::vector<uint32_t>& firstTri) {
    ExportStats& st = bk.res.stats;
    std::set<std::pair<std::string, std::string>> told;
    size_t more = 0;
    for (size_t i = 0; i < pairs.size(); i++) {
        const uint32_t a = pairs[i].behind, b = pairs[i].front;
        ExportStats::SortError& e = st.sortErrors[i];
        if (e.share < kCrossShare) break;
        // Streaming cuts one object into several, all with its name.
        const bool same = bk.exporters[a].obj == bk.exporters[b].obj;
        // A skinned mesh is posed on the console, and moves.
        if (bk.exporters[a].obj->skin || bk.exporters[b].obj->skin) continue;
        if (told.count(std::minmax(e.behind, e.front))) continue;
        e.crossing =
            !same && sortcheck::meshesCross(&tris[firstTri[a]], firstTri[a + 1] - firstTri[a], &tris[firstTri[b]],
                                            firstTri[b + 1] - firstTri[b], kTouch * 4096.f / bk.gte);
        // Cutting the front triangle up helps only when it is long.
        if (!e.crossing && e.share < kBlatantShare && (e.share < kLongShare || e.frontEdge <= 2 * bk.playerHeight))
            continue;
        told.insert(std::minmax(e.behind, e.front));
        if (told.size() > kMaxSortWarnings) {
            more++;
            continue;
        }
        const std::string share = std::to_string(std::max(1, roundToInt(e.share * 100)));
        char edge[32];
        std::snprintf(edge, sizeof edge, "%.1f", double(e.frontEdge));
        e.warning = int(bk.res.warnings.size());
        if (e.crossing)
            bk.res.warnings.push_back(e.behind + " and " + e.front +
                                      " cut through each other: the PS1 has no depth buffer, so " + e.behind +
                                      " shows through " + e.front + " on up to " + share +
                                      "% of the screen. Move them apart, or cut away the part that is inside");
        else
            bk.res.warnings.push_back(
                (same ? e.behind + " draws over nearer parts of itself"
                      : e.behind + " draws over " + e.front + ", which is nearer,") +
                " on up to " + share + "% of the screen: the PS1 sorts whole triangles by their farthest corner, and " +
                e.front + " has one " + edge + " units long there. Cut " + e.front + " into smaller triangles");
    }
    if (more)
        bk.res.warnings.push_back(std::to_string(more) + (more == 1 ? " more pair" : " more pairs") +
                                  " of objects draw in the wrong order; fix the ones above first");
}

}  // namespace

void checkSorting(BakedExport& bk) {
    ExportStats& st = bk.res.stats;
    st.sortErrors.clear();
    std::vector<uint32_t> firstTri;
    const std::vector<sortcheck::Tri> tris = worldTriangles(bk.exporters, bk.gte, firstTri);
    const std::vector<Pose> views = cameraViews(bk, tris.size());
    st.sortViews = int(views.size());
    sortcheck::Options o;
    o.otSize = st.orderingTableSize;
    if (bk.scene.settings.fog.enabled && bk.scene.settings.fog.density > 0)
        o.farZ = 20000.f / float(bk.scene.settings.fog.density);
    std::vector<sortcheck::Pair> pairs;
    sortcheck::Pixels px;
    for (size_t i = 0; i < views.size(); i++) {
        if (bk.rooms.empty()) {
            sortcheck::draw(tris, nullptr, views[i].view, o, px);
        } else {
            const std::vector<uint32_t> seen = visibleThroughRooms(bk.rooms, st, views[i], bk.gte, firstTri);
            sortcheck::draw(tris, &seen, views[i].view, o, px);
        }
        sortcheck::accumulate(tris, px, int(i), o, pairs);
    }
    std::stable_sort(pairs.begin(), pairs.end(), [](const auto& a, const auto& b) { return a.worst > b.worst; });
    const float unit = bk.gte / 4096.f;
    for (const sortcheck::Pair& p : pairs) {
        const View& v = views[size_t(p.view)].view;
        st.sortErrors.push_back({bk.exporters[p.behind].obj->name, bk.exporters[p.front].obj->name,
                                 float(p.worst) * sortcheck::kPixelShare, p.views, false,
                                 sortcheck::longestEdge(tris[p.behindTri]) * unit,
                                 sortcheck::longestEdge(tris[p.frontTri]) * unit, v.eye * unit, v.yaw, v.pitch, -1});
    }
    warnSorting(bk, pairs, tris, firstTri);
}

}  // namespace baked_export

}  // namespace splashpack_detail

}  // namespace splash
