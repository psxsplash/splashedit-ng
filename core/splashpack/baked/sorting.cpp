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
// Triangles drawn at most, over all poses: about 0.2 s. A bigger scene is
// looked at from fewer places.
constexpr size_t kMaxDrawn = 6'000'000;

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
        for (const PsxTri& t : e.tris) {
            sortcheck::Tri& o = out.emplace_back();
            for (int k = 0; k < 3; k++)
                o.v[k] = at + rotate(e.flat->worldRotation, {float(t.v[k].vx), -float(t.v[k].vy), float(t.v[k].vz)});
            o.object = uint32_t(i);
            o.decal = t.decal;
        }
    }
    firstTri.push_back(uint32_t(out.size()));
    return out;
}

// Where the camera can be: the player's eye over the nav floor, level and
// looking down a little, and each key of a cutscene's camera.
std::vector<View> cameraViews(const BakedExport& bk, size_t triangles) {
    std::vector<View> views;
    const float gte = bk.gte;
    const float up = bk.playerHeight * 4096.f / gte;
    const size_t poses = std::clamp<size_t>(kMaxDrawn / std::max<size_t>(triangles, 1), 16, size_t(kStandPoints * kYaws * 2));
    std::vector<Vec3> eyes;
    std::vector<NavPoint> stand;
    // With Fixed cameras the player's eye is not where the scene is seen from,
    // and what they see is baked in the right order.
    if ((bk.playerObj || bk.navObj) && bk.backgrounds.empty()) {
        eyes.push_back(toGte(bk.playerPos, gte));
        stand = navPoints(bk.res.stats, int(poses / (kYaws * 2)));
    }
    // More regions than poses: every n-th of them.
    const size_t keep = std::max<size_t>(1, poses / (kYaws * 2)), step = (stand.size() + keep - 1) / keep;
    for (size_t i = 0; i < stand.size(); i += std::max<size_t>(step, 1)) eyes.push_back(toGte(stand[i].at, gte) + Vec3{0, up, 0});
    constexpr float kTurn = 6.2831853f;
    for (const Vec3& e : eyes)
        for (int y = 0; y < kYaws; y++)
            for (float pitch : {0.f, kTurn / 16}) views.push_back({e, kTurn * float(y) / kYaws, pitch});
    auto at = [](const CutsceneTrack& t, int frame) {
        const Keyframe *a = nullptr, *b = nullptr;
        for (const Keyframe& k : t.keyframes) {
            if (k.frame <= frame && (!a || k.frame >= a->frame)) a = &k;
            if (k.frame >= frame && (!b || k.frame < b->frame)) b = &k;
        }
        if (!a) a = b;
        if (!b) b = a;
        const float s = b->frame > a->frame ? float(frame - a->frame) / float(b->frame - a->frame) : 0.f;
        const Vec3 p{a->value[0], a->value[1], a->value[2]}, q{b->value[0], b->value[1], b->value[2]};
        return p + (q - p) * s;
    };
    for (const Cutscene& c : bk.scene.cutscenes) {
        const CutsceneTrack *pos = nullptr, *rot = nullptr;
        for (const CutsceneTrack& t : c.tracks) {
            if (t.keyframes.empty()) continue;
            if (t.type == TrackType::CameraPosition) pos = &t;
            if (t.type == TrackType::CameraRotation) rot = &t;
        }
        if (!pos || !rot) continue;  // the rest of the pose is wherever the player left the camera
        std::set<int> frames;
        for (const CutsceneTrack* t : {pos, rot})
            for (const Keyframe& k : t->keyframes) frames.insert(k.frame);
        for (int f : frames) {
            const Vec3 r = at(*rot, f) * (kTurn / 360.f);
            views.push_back({toGte(at(*pos, f), gte), r.y, r.x});
        }
    }
    return views;
}

// The rooms psxsplash draws from `view`: the one the camera is in and those
// seen through portals (Renderer::RenderWithRooms). Empty = every triangle.
struct RoomSight {
    const RoomSet& rs;
    float gte;
    View view;
    std::vector<bool> seen;

    void look(size_t room, float x0, float y0, float x1, float y1, int depth) {
        seen[room] = true;
        if (depth == 0) return;
        const float cy = std::cos(view.yaw), sy = std::sin(view.yaw), cp = std::cos(view.pitch), sp = std::sin(view.pitch);
        const Vec3 right{cy, 0, -sy}, fwd{sy * cp, -sp, cy * cp}, up{sy * sp, cp, cy * sp};
        const RoomOut& r = rs.rooms[room];
        for (uint32_t i = 0; i < r.portalRefCount; i++) {
            const RoomPortalRef& ref = rs.portalRefs[r.firstPortalRef + i];
            const PortalFrame& f = rs.portals[ref.portalIndex].frame;
            float a0 = 1e9f, b0 = 1e9f, a1 = -1e9f, b1 = -1e9f;
            int behind = 0;
            for (int c = 0; c < 4; c++) {
                const Vec3 w = f.center + f.right * ((c & 1 ? 1.f : -1.f) * f.halfW) + f.up * ((c & 2 ? 1.f : -1.f) * f.halfH);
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
            if (a0 < a1 && b0 < b1) look(ref.otherRoom, a0, b0, a1, b1, depth - 1);
        }
    }
};

std::vector<uint32_t> visibleThroughRooms(const RoomSet& rs, const View& v, float gte, const std::vector<uint32_t>& firstTri) {
    RoomSight s{rs, gte, v, std::vector<bool>(rs.rooms.size(), false)};
    const Vec3 at = v.eye * (gte / 4096.f);
    bool inside = false;
    for (size_t r = 0; r < rs.realRooms(); r++) {
        const RoomOut& o = rs.rooms[r];
        if (at.x < o.min.x || at.x > o.max.x || at.y < o.min.y || at.y > o.max.y || at.z < o.min.z || at.z > o.max.z) continue;
        inside = true;
        s.look(r, -160.f / 120, -1, 160.f / 120, 1, 8);
    }
    s.seen.back() = true;
    if (!inside) std::fill(s.seen.begin(), s.seen.end(), true);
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
constexpr size_t kMaxSortWarnings = 5;

// Warnings for the pairs worth fixing, worst first, one per two objects.
void warnSorting(BakedExport& bk, const std::vector<sortcheck::Pair>& pairs) {
    ExportStats& st = bk.res.stats;
    std::set<std::pair<uint32_t, uint32_t>> told;
    size_t more = 0;
    for (size_t i = 0; i < pairs.size(); i++) {
        const uint32_t a = pairs[i].behind, b = pairs[i].front;
        // A skinned mesh is posed on the console, and moves.
        if (bk.exporters[a].obj->skin || bk.exporters[b].obj->skin) continue;
        ExportStats::SortError& e = st.sortErrors[i];
        // Cutting the front triangle up helps only when it is long.
        const bool tooLong = e.share >= kLongShare && e.frontEdge > 2 * bk.playerHeight;
        const bool sunk = a != b && e.crossing && e.share >= kCrossShare;
        if ((!sunk && !tooLong) || !told.insert(std::minmax(a, b)).second) continue;
        if (told.size() > kMaxSortWarnings) {
            more++;
            continue;
        }
        const std::string share = std::to_string(std::max(1, roundToInt(e.share * 100)));
        char edge[32];
        std::snprintf(edge, sizeof edge, "%.1f", double(e.frontEdge));
        if (sunk)
            e.warning = e.behind + " and " + e.front + " cut through each other: the PS1 has no depth buffer, so " + e.behind +
                        " shows through " + e.front + " on up to " + share +
                        "% of the screen. Move them apart, or cut away the part that is inside";
        else
            e.warning = (a == b ? e.behind + " draws over nearer parts of itself" : e.behind + " draws over " + e.front + ", which is nearer,") +
                        " on up to " + share + "% of the screen: the PS1 sorts whole triangles by their farthest corner, and " + e.front +
                        " has one " + edge + " units long there. Cut " + e.front + " into smaller triangles";
        bk.res.warnings.push_back(e.warning);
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
    const std::vector<View> views = cameraViews(bk, tris.size());
    st.sortViews = int(views.size());
    sortcheck::Options o;
    o.otSize = st.orderingTableSize;
    if (bk.scene.settings.fog.enabled && bk.scene.settings.fog.density > 0) o.farZ = 20000.f / float(bk.scene.settings.fog.density);
    std::vector<sortcheck::Pair> pairs;
    sortcheck::Pixels px;
    for (size_t i = 0; i < views.size(); i++) {
        if (bk.rooms.empty()) {
            sortcheck::draw(tris, nullptr, views[i], o, px);
        } else {
            const std::vector<uint32_t> seen = visibleThroughRooms(bk.rooms, views[i], bk.gte, firstTri);
            sortcheck::draw(tris, &seen, views[i], o, px);
        }
        sortcheck::accumulate(tris, px, int(i), o, pairs);
    }
    std::stable_sort(pairs.begin(), pairs.end(), [](const auto& a, const auto& b) { return a.worst > b.worst; });
    const float unit = bk.gte / 4096.f;
    for (const sortcheck::Pair& p : pairs) {
        const View& v = views[size_t(p.view)];
        const bool crossing = sortcheck::meshesCross(&tris[firstTri[p.behind]], firstTri[p.behind + 1] - firstTri[p.behind],
                                                     &tris[firstTri[p.front]], firstTri[p.front + 1] - firstTri[p.front],
                                                     kTouch / unit);
        st.sortErrors.push_back({bk.exporters[p.behind].obj->name, bk.exporters[p.front].obj->name,
                                 float(p.worst) * sortcheck::kPixelShare, p.views, crossing,
                                 sortcheck::longestEdge(tris[p.behindTri]) * unit, sortcheck::longestEdge(tris[p.frontTri]) * unit,
                                 v.eye * unit, v.yaw, v.pitch, {}});
    }
    warnSorting(bk, pairs);
}

}  // namespace baked_export

}  // namespace splashpack_detail

}  // namespace splash
