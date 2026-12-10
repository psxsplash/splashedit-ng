#include "splashpack/internal.hh"

namespace splash {

namespace splashpack_detail {

// Picks the static scenery, plans the regions, and cuts objects that span
// more than one region into one exporter per region. The first part keeps the
// object's index; the others go at the end, so no other object's index moves.
void planStreaming(const Scene& scene, std::vector<ExpObject>& exporters, std::vector<bool>& streamed,
                   std::vector<StreamRegionOut>& regions, const std::vector<std::string>& luaSources,
                   const std::vector<const FlatObject*>& interactables, float gte, ExportResult& res) {
    ExportStats& st = res.stats;
    const std::string pre = "World streaming: ";

    // Anything a script, track or interaction can reach keeps its triangles in RAM.
    std::set<std::string> trackTargets;
    auto addTracks = [&](const std::vector<CutsceneTrack>& tracks) {
        for (const CutsceneTrack& t : tracks)
            if (t.type == TrackType::ObjectPosition || t.type == TrackType::ObjectRotation ||
                t.type == TrackType::ObjectActive || t.type == TrackType::ObjectUVOffset)
                trackTargets.insert(t.target);
    };
    for (const Cutscene& c : scene.cutscenes) addTracks(c.tracks);
    for (const Animation& a : scene.animations) addTracks(a.tracks);
    auto namedInLua = [&](const std::string& name) {
        for (const std::string& src : luaSources)
            if (src.find('"' + name + '"') != std::string::npos || src.find('\'' + name + '\'') != std::string::npos)
                return true;
        return false;
    };

    std::vector<stream::Candidate> cands;
    std::vector<std::vector<float>> triLowY;  // per candidate, per tri: lowest world Y (scene view overlay)
    for (size_t i = 0; i < exporters.size(); i++) {
        const ExpObject& e = exporters[i];
        if (e.tris.empty() || e.obj->script || e.obj->skin || e.obj->agent) continue;
        if (e.obj->collider && e.obj->collider->kind == ColliderKind::Dynamic) continue;
        if (std::any_of(interactables.begin(), interactables.end(), [&](const FlatObject* fo) { return fo->object == e.obj; }))
            continue;
        if (trackTargets.count(e.obj->name) || namedInLua(e.obj->name)) continue;
        stream::Candidate c{int(i), {INT32_MAX, INT32_MAX, INT32_MIN, INT32_MIN}, {}};
        std::vector<float> lowY;
        for (size_t t = 0; t < e.tris.size(); t++) {
            stream::Box b{INT32_MAX, INT32_MAX, INT32_MIN, INT32_MIN};
            float low = FLT_MAX;
            for (int k = 0; k < 3; k++) {
                Vec3 p = e.flat->localToWorld.point(e.triPositions[t * 3 + size_t(k)]);
                low = std::min(low, p.y);
                int32_t x = toWorldFixed12(p.x / gte), z = toWorldFixed12(p.z / gte);
                b = {std::min(b.minX, x), std::min(b.minZ, z), std::max(b.maxX, x), std::max(b.maxZ, z)};
            }
            c.bounds = {std::min(c.bounds.minX, b.minX), std::min(c.bounds.minZ, b.minZ), std::max(c.bounds.maxX, b.maxX),
                        std::max(c.bounds.maxZ, b.maxZ)};
            c.tris.push_back(b);
            lowY.push_back(low);
        }
        cands.push_back(std::move(c));
        triLowY.push_back(std::move(lowY));
    }
    auto warn = [&](StreamProblem kind, const std::string& title, const std::string& body) {
        st.streamWarnings.push_back({kind, title, body});
        res.warnings.push_back(pre + title + ". " + body);
    };
    if (cands.empty()) {
        warn(StreamProblem::NothingStreams, "Nothing can stream",
             "Objects with a script, a skin, an interaction, an agent, a dynamic collider or an animation track stay loaded, and so "
             "do objects a script names. Take the script off scenery that does not need one, or turn streaming off.");
        return;
    }

    // Nothing past the fog wall or the ordering table is drawn, so a region
    // must be resident by then.
    int64_t draw = st.orderingTableSize;
    if (scene.settings.fog.enabled && scene.settings.fog.density > 0)
        draw = std::min<int64_t>(draw, 20000 / std::clamp(scene.settings.fog.density, 1, 10));
    stream::Plan plan = stream::plan(cands, draw);

    size_t extra = 0;
    std::map<int, int> firstPart;
    for (const stream::Region& r : plan.regions)
        for (const stream::Piece& p : r.pieces)
            if (!firstPart.emplace(p.candidate, 0).second) extra++;
    if (plan.regions.size() > 65535 || plan.pieceCount() > 65535 || exporters.size() + extra > 65535) {
        warn(StreamProblem::TooManyObjects, "Too many pieces to stream",
             "The world splits into " + std::to_string(plan.regions.size()) + " regions and " +
                 std::to_string(exporters.size() + extra) +
                 " objects, more than a scene holds (65535), so it exports without streaming. Merge small props into "
                 "bigger meshes.");
        return;
    }

    // Cut. Parts come out in region order, which is also .geo order.
    firstPart.clear();
    std::vector<std::pair<size_t, const stream::Piece*>> parts;  // exporter index, piece
    const size_t original = exporters.size();
    for (const stream::Region& r : plan.regions)
        for (const stream::Piece& p : r.pieces) {
            const size_t src = size_t(cands[size_t(p.candidate)].object);
            size_t dst = src;
            if (!firstPart.emplace(p.candidate, 0).second) {
                dst = exporters.size();
                exporters.push_back(exporters[src]);  // whole copy; trimmed below
            }
            parts.push_back({dst, &p});
        }
    streamed.assign(exporters.size(), false);
    std::vector<std::vector<PsxTri>> srcTris(original);
    std::vector<std::vector<Vec3>> srcPos(original);
    for (const stream::Candidate& c : cands) {
        srcTris[size_t(c.object)] = exporters[size_t(c.object)].tris;
        srcPos[size_t(c.object)] = exporters[size_t(c.object)].triPositions;
    }
    for (auto& [dst, piece] : parts) {
        const size_t src = size_t(cands[size_t(piece->candidate)].object);
        ExpObject& e = exporters[dst];
        const bool cut = piece->tris.size() != srcTris[src].size();
        e.tris.clear();
        e.triPositions.clear();
        for (int t : piece->tris) {
            e.tris.push_back(srcTris[src][size_t(t)]);
            for (int k = 0; k < 3; k++) e.triPositions.push_back(srcPos[src][size_t(t) * 3 + size_t(k)]);
        }
        if (cut) {
            Bounds b(e.triPositions[0], Vec3{0, 0, 0});
            for (const Vec3& v : e.triPositions) b.encapsulate(v);
            e.pieceBounds = b;
        }
        streamed[dst] = true;
    }

    size_t pi = 0;
    for (const stream::Region& r : plan.regions) {
        StreamRegionOut out{r.bounds, r.byteSize, r.firstSector, {}};
        for (size_t k = 0; k < r.pieces.size(); k++, pi++)
            out.objects.push_back({uint16_t(parts[pi].first), uint16_t(r.pieces[k].tris.size())});
        regions.push_back(std::move(out));
        st.streamRegionBounds.push_back({r.bounds.minX, r.bounds.minZ, r.bounds.maxX, r.bounds.maxZ});
        float low = FLT_MAX;
        for (const stream::Piece& pc : r.pieces)
            for (int t : pc.tris) low = std::min(low, triLowY[size_t(pc.candidate)][size_t(t)]);
        st.streamRegionFloor.push_back(low);
    }

    st.streamRegions = int(plan.regions.size());
    st.streamedObjects = int(cands.size());
    st.streamSplitObjects = int(extra);
    st.streamSlots = plan.slotCount;
    st.streamSlotsWanted = plan.slotsWanted;
    st.streamSlotBytes = plan.slotBytes;
    st.streamLoadRadius = plan.loadRadius;
    st.streamRegionSize = plan.cell;
    st.streamedTriBytes = plan.streamedTriBytes;
    st.streamDrawTris = plan.drawTris;
    st.streamTableBytes = plan.tableBytes();

    // Problems, each with what to do about it.
    std::vector<uint32_t> sizes;
    for (const stream::Region& r : plan.regions) sizes.push_back(r.byteSize);
    std::sort(sizes.begin(), sizes.end());
    const uint32_t median = sizes[sizes.size() / 2];
    // Shortening the draw distance is the fix the inspector offers for these.
    if (sizes.back() > stream::kLargeRegionBytes)
        warn(StreamProblem::LargeRegion, "A region is slow to load",
             "The biggest region holds " + std::to_string(sizes.back() / 1024) +
                 " KB of triangles, which takes long to read from the disc while the player moves. A shorter draw "
                 "distance lets regions be smaller.");
    else if (plan.regions.size() > 1 && sizes.back() > 2 * median)
        warn(StreamProblem::UnevenRegions, "One area is much denser",
             "The biggest region is " + std::to_string(sizes.back() / 1024) + " KB while most are " +
                 std::to_string(median / 1024) +
                 " KB, and every streaming slot is as big as the biggest region. Spread that area's detail out, or "
                 "simplify its meshes.");
    if (plan.slotsWanted > stream::kMaxSlots)
        warn(StreamProblem::TooManyNear, "Far scenery may appear late",
             "Up to " + std::to_string(plan.slotsWanted - 1) + " regions are near the camera at once, but psxsplash keeps " +
                 std::to_string(stream::kMaxSlots) + ". A shorter draw distance needs fewer.");
    // Without fog or the edge fade the draw distance is a hard edge: scenery
    // past it is not drawn at all, and appears whole as the camera comes
    // within reach. The edge fade brings it in from the background colour.
    if (!scene.settings.edgeFade && !(scene.settings.fog.enabled && scene.settings.fog.density > 0)) {
        stream::Box w = plan.regions.front().bounds;
        for (const stream::Region& r : plan.regions)
            w = {std::min(w.minX, r.bounds.minX), std::min(w.minZ, r.bounds.minZ), std::max(w.maxX, r.bounds.maxX),
                 std::max(w.maxZ, r.bounds.maxZ)};
        const double across = std::hypot(double(w.maxX) - w.minX, double(w.maxZ) - w.minZ);
        if (across > double(draw)) {
            const int density = fogDensityWithin(uint32_t(draw));
            auto metres = [&](double depth) {
                char m[32];
                std::snprintf(m, sizeof m, "%.1f m", depth * gte / 4096.0);
                return std::string(m);
            };
            warn(StreamProblem::FarPopIn, "Far scenery pops in",
                 "With fog off, nothing past the draw distance (" + metres(double(draw)) +
                     " from the camera) is drawn, so far scenery appears all at once as the player walks. Turn fog on: density " +
                     std::to_string(density) + " fades it out by " + metres(20000.0 / density) + ", before that edge.");
        }
    }
    if (st.streamRamSaved() <= 0)
        warn(StreamProblem::NoSaving, "Streaming does not save RAM here",
             "The scenery is " + std::to_string(st.streamedTriBytes / 1024) + " KB and streaming sets aside " +
                 std::to_string(st.streamPoolBytes() / 1024) +
                 " KB for the regions near the camera. Streaming pays off when the world is much bigger than the draw "
                 "distance: shorten the draw distance, or turn streaming off for this scene.");
    for (const std::string& src : luaSources)
        if (src.find("PlayCDDA") != std::string::npos) {
            warn(StreamProblem::CdMusic, "CD music will not play",
                 "A script plays CD music (Audio.PlayCDDA), but a streamed scene keeps the disc drive busy with the "
                 "world. Use SPU audio for this scene's music, or turn streaming off.");
            break;
        }
}

}  // namespace splashpack_detail

}  // namespace splash
