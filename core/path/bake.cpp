#include <algorithm>
#include <cmath>
#include <cstdio>
#include <set>

#include "path.hh"
#include "path/internal.hh"

namespace splash {

using namespace path_detail;

namespace {

std::string luaStr(const std::string& s) {
    std::string o = "\"";
    for (unsigned char ch : s) {
        if (ch == '"' || ch == '\\')
            o += '\\', o += char(ch);
        else if (ch < 32 || ch == 127) {
            char b[8];
            std::snprintf(b, sizeof b, "\\%03d", ch);
            o += b;
        } else
            o += char(ch);
    }
    return o + "\"";
}

// One path as the generated Lua and the bake see it.
struct PathInfo {
    const FlatObject* fo;
    PathCurve curve;
    int lapFrames = 0;        // at the path's own speed
    std::vector<int> groups;  // indices into PathBake::groups
    struct Plain {
        std::string name;
        int group;
        int offsetFrames;
    };
    std::vector<Plain> plain;
    struct Agent {
        std::string name;
        int stride, start, speedRaw;
    };
    std::vector<Agent> agents;
    bool table = false;  // a sample table for the camera and agents
};

constexpr int kLuaSamples = 64;
constexpr int kLuaOne = 1 << 22;  // progress units along a path in the Lua driver

int lapFramesFor(float length, float speed) { return std::max(1, roundToInt(length / speed * 30.f)); }

std::string followerLabel(const FlatObject& fo) { return "'" + fo.object->name + "'"; }

}  // namespace

PathBake bakePaths(const Scene& in, const std::function<std::string(const std::string&)>& readSource) {
    PathBake b;
    b.scene = in;
    Scene& sc = b.scene;
    const float gte = sc.settings.gteScaling;
    std::vector<FlatObject> flat = flatten(sc);

    // Timeline tracks first: they need only the curves.
    auto bakeTracks = [&](std::vector<CutsceneTrack>& tracks, const std::string& where, bool animation) {
        std::vector<CutsceneTrack> keep;
        for (const CutsceneTrack& t : tracks) {
            if (t.type != TrackType::FollowPath) {
                keep.push_back(t);
                continue;
            }
            const std::string label = where + ": follow path track (" + (t.target.empty() ? "camera" : t.target) + ")";
            if (animation && t.target.empty()) {
                b.warnings.push_back(label + " left out: animations have no camera tracks");
                continue;
            }
            std::string problem;
            CutsceneTrack baked = bakeFollowTrack(sc, t, &problem);
            if (!problem.empty()) b.warnings.push_back(label + ": " + problem);
            for (const CutsceneTrack& o : tracks)
                if (o.type == baked.type && o.target == baked.target)
                    b.warnings.push_back(label + " and a position track drive the same " +
                                         (t.target.empty() ? std::string("camera") : "object") +
                                         "; the later one wins");
            if (!baked.keyframes.empty()) keep.push_back(std::move(baked));
        }
        tracks = std::move(keep);
    };
    for (Cutscene& c : sc.cutscenes) bakeTracks(c.tracks, "cutscene '" + c.name + "'", false);
    for (Animation& a : sc.animations) bakeTracks(a.tracks, "animation '" + a.name + "'", true);

    // Paths.
    std::vector<PathInfo> paths;
    std::set<std::string> names;
    for (const FlatObject& fo : flat) {
        if (!fo.object->path || !fo.activeInHierarchy) continue;
        if (!names.insert(fo.object->name).second) {
            b.errors.push_back("two paths are named '" + fo.object->name + "' (scripts and followers name a path)");
            continue;
        }
        PathInfo pi{&fo, worldCurve(fo)};
        const float sp = fo.object->path->speed;
        pi.lapFrames = sp > 0 && pi.curve.length > 0 ? lapFramesFor(pi.curve.length, sp) : 0;
        if (fo.object->path->points.size() < 2)
            b.warnings.push_back("path '" + fo.object->name + "' has fewer than 2 points: nothing rides it");
        paths.push_back(std::move(pi));
    }
    auto pathIndex = [&](const std::string& name) -> int {
        for (size_t i = 0; i < paths.size(); i++)
            if (paths[i].fo->object->name == name) return int(i);
        return -1;
    };

    // Followers. Animation-driven ones group by (path, speed); a group is one animation of at most 8 tracks.
    std::set<std::string> animated;  // targets the user's own position tracks drive
    for (const Cutscene& c : in.cutscenes)
        for (const CutsceneTrack& t : c.tracks)
            if (t.type == TrackType::ObjectPosition) animated.insert(t.target);
    for (const Animation& a : in.animations)
        for (const CutsceneTrack& t : a.tracks)
            if (t.type == TrackType::ObjectPosition) animated.insert(t.target);
    struct Pending {
        const FlatObject* fo;
        int path;
        float speed;
    };
    std::vector<Pending> plain;
    std::set<std::string> followerNames;
    for (const FlatObject& fo : flat) {
        if (!fo.object->followPath || !fo.activeInHierarchy) continue;
        const FollowPathComponent& f = *fo.object->followPath;
        const std::string who = followerLabel(fo);
        const int pi = pathIndex(f.path);
        if (pi < 0) {
            b.warnings.push_back(
                who + " follows " +
                (f.path.empty() ? std::string("no path") : "path '" + f.path + "', which is not in the scene"));
            continue;
        }
        if (!followerNames.insert(fo.object->name).second)
            b.warnings.push_back("two followers are named " + who + ": the console finds the first by name");
        PathInfo& p = paths[size_t(pi)];
        const float speed = f.speed > 0 ? f.speed : p.fo->object->path->speed;
        if (fo.object->agent) {
            if (!fo.object->agent->waypoints.empty())
                b.warnings.push_back(who + " follows path '" + f.path +
                                     "' and has patrol waypoints: they fight over where it walks");
            const float spacing = p.curve.length / float(kLuaSamples - 1);
            const float want = std::max(1.0f, fo.object->agent->stopDistance * 3.f);
            PathInfo::Agent a;
            a.name = fo.object->name;
            a.stride = spacing > 0 ? std::clamp(int(std::ceil(want / spacing)), 1, kLuaSamples - 1) : 1;
            a.start = roundToInt(f.startOffset * float(kLuaSamples - 1));
            a.speedRaw = f.speed > 0 ? clampv(roundToInt(f.speed / 30.f / gte * 4096.f), 1, 65535) : 0;
            p.agents.push_back(a);
            p.table = true;
            continue;
        }
        if (!fo.object->mesh)
            b.warnings.push_back(who + " follows path '" + f.path +
                                 "' but has no mesh: the console has nothing to move");
        if (!fo.object->children.empty())
            b.warnings.push_back(who + " follows path '" + f.path +
                                 "': its children stay where they are on the console");
        if (animated.count(fo.object->name))
            b.warnings.push_back(who + " follows path '" + f.path + "' and an animation or cutscene also moves it");
        if (!(speed > 0) || p.curve.length <= 0) {
            b.warnings.push_back(who + " follows path '" + f.path +
                                 "' at speed 0 or along no length: it does not move");
            continue;
        }
        plain.push_back({&fo, pi, speed});
    }

    // Bake the animation groups.
    std::set<std::string> taken;
    for (const Animation& a : sc.animations) taken.insert(a.name);
    int serial = 0;
    std::vector<Animation> generated;
    std::vector<bool> done(plain.size(), false);
    for (size_t i = 0; i < plain.size(); i++) {
        if (done[i]) continue;
        const PathInfo& p = paths[size_t(plain[i].path)];
        const PathComponent& pc = *p.fo->object->path;
        Animation anim;
        do anim.name = "~path" + std::to_string(++serial);
        while (taken.count(anim.name));
        taken.insert(anim.name);
        PathBake::Group g;
        g.animation = anim.name;
        g.path = p.fo->object->name;
        int lap = lapFramesFor(p.curve.length, plain[i].speed);
        const int cycleMul = pc.mode == PathMode::PingPong ? 2 : 1;
        if (lap * cycleMul > kPathMaxFrames) {
            b.warnings.push_back("path '" + g.path + "': a lap at that speed is longer than " +
                                 std::to_string(kPathMaxFrames) +
                                 " frames, the longest an animation plays; it rides faster");
            lap = kPathMaxFrames / cycleMul;
        }
        g.lapFrames = lap;
        int tracks = 0, duration = 0;
        const int gi = int(b.groups.size());
        for (size_t j = i; j < plain.size(); j++) {
            if (done[j] || plain[j].path != plain[i].path || std::fabs(plain[j].speed - plain[i].speed) > 1e-4f)
                continue;
            const FollowPathComponent& f = *plain[j].fo->object->followPath;
            const int need = f.faceAlong ? 2 : 1;
            if (tracks + need > kPathMaxAnimTracks) continue;
            tracks += need;
            done[j] = true;
            const std::string& name = plain[j].fo->object->name;
            g.followers.push_back(name);
            // Frames of this follower's keys.
            const float off = f.startOffset;
            const int frames =
                pc.mode == PathMode::Once ? std::max(1, roundToInt((1.f - off) * float(lap))) : lap * cycleMul;
            duration = std::max(duration, frames);
            std::vector<std::vector<float>> per;
            std::vector<Vec3> pos;
            std::vector<float> yaw;
            float prevYaw = 0;
            for (int fr = 0; fr <= frames; fr++) {
                const float laps = float(fr) / float(lap) + off;
                const float t = modeProgress(pc.mode, laps);
                Vec3 d = curveDirection(p.curve, t);
                if (pc.mode == PathMode::PingPong && std::fmod(laps, 2.f) > 1.f) d = d * -1.f;
                float y = sqrMagnitude(d) > 0 ? yawDegrees(d) : prevYaw;
                if (fr > 0) {
                    while (y - prevYaw > 180.f) y -= 360.f;
                    while (y - prevYaw < -180.f) y += 360.f;
                }
                prevYaw = y;
                const Vec3 q = curvePoint(p.curve, t);
                pos.push_back(q);
                yaw.push_back(y);
                std::vector<float> row{q.x, q.y, q.z};
                if (f.faceAlong) row.push_back(y * 0.005f);  // a degree weighs as 5 mm
                per.push_back(row);
            }
            float err = 0;
            const std::vector<int> keys = fitKeys(per, kPathMaxKeys, &err);
            g.keys = std::max(g.keys, int(keys.size()));
            g.maxError = std::max(g.maxError, err);
            CutsceneTrack tp;
            tp.type = TrackType::ObjectPosition;
            tp.target = name;
            CutsceneTrack tr;
            tr.type = TrackType::ObjectRotation;
            tr.target = name;
            bool outOfRange = false, spun = false;
            for (int k : keys) {
                Keyframe kp;
                kp.frame = k;
                kp.value = {pos[size_t(k)].x, pos[size_t(k)].y, pos[size_t(k)].z};
                for (float v : kp.value)
                    if (std::fabs(v / gte * 4096.f) > 32767.f) outOfRange = true;
                tp.keyframes.push_back(kp);
                Keyframe kr;
                kr.frame = k;
                kr.value = {0, yaw[size_t(k)], 0};
                if (std::fabs(yaw[size_t(k)] * 1024.f / 180.f) > 32767.f) spun = true;
                tr.keyframes.push_back(kr);
            }
            anim.tracks.push_back(std::move(tp));
            if (f.faceAlong) anim.tracks.push_back(std::move(tr));
            if (outOfRange)
                b.warnings.push_back(
                    "'" + name + "' rides path '" + g.path + "' further than " +
                    std::to_string(int(32767.f / 4096.f * gte)) +
                    " m from the origin, more than an animation key holds (16 bits at this GTE scaling)");
            if (spun)
                b.warnings.push_back("'" + name + "' turns more than 16 times a lap on path '" + g.path +
                                     "'; its turning is cut");
            if (err > 0.05f)
                b.warnings.push_back("'" + name + "' on path '" + g.path + "': " + std::to_string(kPathMaxKeys) +
                                     " keys a lap cut corners by up to " + cm(err) +
                                     "; shorten the path or use more paths");
            paths[size_t(plain[j].path)].plain.push_back({name, gi, roundToInt(off * float(lap))});
        }
        anim.durationFrames = duration;
        paths[size_t(plain[i].path)].groups.push_back(gi);
        b.groups.push_back(g);
        generated.push_back(std::move(anim));
    }
    // psxsplash loads at most 16 animations: the user's come first.
    const size_t room =
        sc.animations.size() < size_t(kPathMaxAnimations) ? kPathMaxAnimations - sc.animations.size() : 0;
    if (generated.size() > room) {
        std::string left;
        for (size_t k = room; k < generated.size(); k++)
            for (const std::string& n : b.groups[k].followers) left += (left.empty() ? "" : ", ") + n;
        b.warnings.push_back("paths need " + std::to_string(generated.size()) + " animations and the scene has " +
                             std::to_string(sc.animations.size()) + " of its own; psxsplash holds " +
                             std::to_string(kPathMaxAnimations) + ", so these do not ride: " + left);
        for (PathInfo& p : paths) {
            p.plain.erase(std::remove_if(p.plain.begin(), p.plain.end(),
                                         [&](const PathInfo::Plain& x) { return x.group >= int(room); }),
                          p.plain.end());
            p.groups.erase(std::remove_if(p.groups.begin(), p.groups.end(), [&](int x) { return x >= int(room); }),
                           p.groups.end());
        }
        generated.resize(room);
        b.groups.resize(room);
    }
    if (generated.size() > size_t(kPathMaxPlaying))
        b.warnings.push_back("paths make " + std::to_string(generated.size()) + " animations; psxsplash plays " +
                             std::to_string(kPathMaxPlaying) +
                             " at once (yours included), so not all of them can run together");
    else if (!generated.empty() && generated.size() + sc.animations.size() > size_t(kPathMaxPlaying))
        b.warnings.push_back("paths make " + std::to_string(generated.size()) + " animations and the scene has " +
                             std::to_string(sc.animations.size()) + ": psxsplash plays " +
                             std::to_string(kPathMaxPlaying) +
                             " at once, and Animation.Play does nothing when all are busy");
    for (Animation& a : generated) sc.animations.push_back(std::move(a));

    if (paths.empty()) return b;

    // The camera can ride any path from Lua: give the paths a sample table
    // when a script asks for it.
    bool camera = false;
    if (readSource) {
        std::set<std::string> files;
        std::function<void(const Object&)> collect = [&](const Object& o) {
            if (o.script) files.insert(o.script->lua);
            if (o.trigger) files.insert(o.trigger->lua);
            for (const Object& c : o.children) collect(c);
        };
        for (const Object& o : in.objects) collect(o);
        if (!in.settings.script.empty()) files.insert(in.settings.script);
        for (const std::string& f : files) {
            if (f.empty()) continue;
            try {
                const std::string src = readSource(f);
                if (src.find("RideCamera") != std::string::npos || src.find("camera_ride") != std::string::npos)
                    camera = true;
            } catch (...) {
            }
        }
    }
    if (camera)
        for (PathInfo& p : paths) p.table = true;

    // The host: a path object that starts active (onUpdate runs on active
    // objects only), one without a script of its own when there is one.
    const PathInfo* host = nullptr;
    for (const PathInfo& p : paths)
        if (p.fo->object->loadsActive() && !p.fo->object->script) {
            host = &p;
            break;
        }
    if (!host)
        for (const PathInfo& p : paths)
            if (p.fo->object->loadsActive()) {
                host = &p;
                break;
            }
    if (!host) {
        b.warnings.push_back(
            "every path starts hidden: the Path table has no object to run on, so agents and the camera do not ride");
        host = &paths[0];
    }

    // The library.
    std::string L;
    L += "-- Generated by SplashEdit from the scene's paths when it exported. Do not edit.\n";
    L += "local P = {}\n_G.Path = P\nlocal ONE = " + std::to_string(kLuaOne) + "\n";
    L += "local list, byObj, cam = {}, nil, nil\n";
    L += "local function def(p) list[#list + 1] = p end\n";
    for (const PathInfo& p : paths) {
        const PathComponent& pc = *p.fo->object->path;
        L += "def({ name = " + luaStr(p.fo->object->name) + ", mode = " + std::to_string(int(pc.mode)) +
             ", auto = " + (pc.autostart ? "true" : "false") + ", closed = " + (p.curve.closed ? "true" : "false") +
             ", lap = " + std::to_string(p.lapFrames) + ",\n  groups = {";
        for (int g : p.groups)
            L += " { " + luaStr(b.groups[size_t(g)].animation) + ", " + std::to_string(b.groups[size_t(g)].lapFrames) +
                 " },";
        L += " },\n  plain = {";
        for (const PathInfo::Plain& f : p.plain) {
            int gl = 0;
            for (size_t k = 0; k < p.groups.size(); k++)
                if (p.groups[k] == f.group) gl = int(k) + 1;
            L += " { " + luaStr(f.name) + ", " + std::to_string(gl) + ", " + std::to_string(f.offsetFrames) + " },";
        }
        L += " },\n  agents = {";
        for (const PathInfo::Agent& a : p.agents)
            L += " { " + luaStr(a.name) + ", " + std::to_string(a.stride) + ", " + std::to_string(a.start) + ", " +
                 std::to_string(a.speedRaw) + " },";
        L += " },\n";
        if (p.table && p.curve.length > 0) {
            const float sp = pc.speed > 0 ? pc.speed : 1.f;
            const double inc = double(kLuaOne) * double(sp) / double(p.curve.length) / 30.0;
            L += "  n = " + std::to_string(kLuaSamples) +
                 ", inc = " + std::to_string(std::clamp(int(std::lround(inc)), 1, 8000000)) + ",\n  pos = {";
            std::string rot;
            float prevYaw = 0, prevPitch = 0;
            for (int i = 0; i < kLuaSamples; i++) {
                const float t = float(i) / float(kLuaSamples - 1);
                const Vec3 q = curvePoint(p.curve, t);
                L += std::to_string(roundToInt(q.x / gte * 4096.f)) + "," +
                     std::to_string(roundToInt(-q.y / gte * 4096.f)) + "," +
                     std::to_string(roundToInt(q.z / gte * 4096.f)) + (i + 1 < kLuaSamples ? "," : "");
                const Vec3 d = curveDirection(p.curve, t);
                float y = sqrMagnitude(d) > 0 ? yawDegrees(d) : prevYaw,
                      x = sqrMagnitude(d) > 0 ? pitchDegrees(d) : prevPitch;
                if (i > 0) {
                    while (y - prevYaw > 180.f) y -= 360.f;
                    while (y - prevYaw < -180.f) y += 360.f;
                }
                prevYaw = y, prevPitch = x;
                // Camera.SetRotation: pi units in 4.12, X negated as the exporter's camera keys.
                rot += std::to_string(roundToInt(-x / 180.f * 4096.f)) + "," +
                       std::to_string(roundToInt(y / 180.f * 4096.f)) + (i + 1 < kLuaSamples ? "," : "");
            }
            L += "},\n  rot = {" + rot + "} })\n";
        } else {
            L += "  n = 0 })\n";
        }
    }
    L += R"LUA(
local raw = FixedPoint.newFromRaw
local function pct(mode, tf, lap, off)
  if lap <= 0 then return 0 end
  local x = tf + off
  if mode == 0 then
    if x >= lap then return 100 end
    return x * 100 / lap
  elseif mode == 1 then
    x = x % (lap + 1)
    if x > lap then x = lap end
    return x * 100 / lap
  end
  x = x % (2 * lap + 1)
  if x > lap then x = 2 * lap - x end
  if x < 0 then x = 0 end
  return x * 100 / lap
end
local function vec() return { x = raw(0), y = raw(0), z = raw(0) } end
local function init()
  if byObj then return end
  byObj = {}
  for _, p in ipairs(list) do
    p.on, p.t = false, 0
    local e = Entity.Find(p.name)
    if e then byObj[e] = { path = p } end
    for _, f in ipairs(p.plain) do
      local o = Entity.Find(f[1])
      if o then byObj[o] = { path = p, plain = f } end
    end
    p.ag = {}
    for _, a in ipairs(p.agents) do
      local r = { actor = Actor.Find(a[1]), stride = a[2], idx = a[3], dir = 1, speed = a[4], on = false, v = vec() }
      if r.idx > p.n - 1 then r.idx = p.n - 1 end
      if r.idx < 0 then r.idx = 0 end
      p.ag[#p.ag + 1] = r
      local o = Entity.Find(a[1])
      if o then byObj[o] = { path = p, agent = r } end
    end
  end
end
local function resolve(x)
  init()
  if x == Camera then return { camera = true } end
  if type(x) == "string" then
    for _, p in ipairs(list) do if p.name == x then return { path = p } end end
    return nil
  end
  if x == nil then return nil end
  return byObj[x]
end
local function moveAgent(p, r)
  if not r.actor or p.n == 0 then return end
  local a = r.idx * 3 + 1
  r.v.x, r.v.y, r.v.z = raw(p.pos[a]), raw(p.pos[a + 1]), raw(p.pos[a + 2])
  Agent.MoveTo(r.actor, r.v)
end
local function stepAgent(p, r)
  if not r.actor or Agent.IsMoving(r.actor) then return end
  local last = p.n - 1
  local nx = r.idx + r.dir * r.stride
  if p.mode == 1 then
    if nx > last then
      if p.closed then nx = nx - last else nx = 0 end
    end
  elseif p.mode == 2 then
    if nx > last then r.dir = -1; nx = 2 * last - nx elseif nx < 0 then r.dir = 1; nx = -nx end
    if nx < 0 then nx = 0 end
    if nx > last then nx = last end
  else
    if r.idx >= last then r.on = false; return end
    if nx > last then nx = last end
  end
  r.idx = nx
  moveAgent(p, r)
end
local function frameOf(p, g)
  local f = Animation.GetFrame(g[1])
  if f >= 0 then return f end
  return g.at or p.t / 4096
end
local function startPath(p)
  if p.on then return end
  p.on, p.t = true, 0
  for _, g in ipairs(p.groups) do
    if not Animation.IsPlaying(g[1]) then Animation.Play(g[1], { loop = p.mode ~= 0 }) end
    if g.from then Animation.SetFrame(g[1], g.from); p.t = g.from * 4096 end
    g.from, g.at = nil, nil
  end
  for _, r in ipairs(p.ag) do
    r.on = true
    if r.speed > 0 and r.actor then Agent.SetSpeed(r.actor, raw(r.speed)) end
    moveAgent(p, r)
  end
end
local function stopPath(p)
  p.on = false
  for _, g in ipairs(p.groups) do
    g.at = frameOf(p, g)
    Animation.Stop(g[1])
  end
  for _, r in ipairs(p.ag) do
    if r.on then r.on = false; if r.actor then Agent.Stop(r.actor) end end
  end
end
local function camPlace()
  local p = cam.path
  local q = cam.p
  local back = false
  if q >= ONE then q = 2 * ONE - q; back = true end
  if q < 0 then q = 0 end
  local n1 = p.n - 1
  local s = q * n1
  local i = s / ONE
  if i >= n1 then i = n1 - 1 end
  local f = (s - i * ONE) / 1024
  local a = i * 3 + 1
  local ps = p.pos
  local v = cam.v
  v.x = raw(ps[a] + (ps[a + 3] - ps[a]) * f / 4096)
  v.y = raw(ps[a + 1] + (ps[a + 4] - ps[a + 1]) * f / 4096)
  v.z = raw(ps[a + 2] + (ps[a + 5] - ps[a + 2]) * f / 4096)
  Camera.SetPosition(v)
  if cam.face then
    local b = i * 2 + 1
    local rs = p.rot
    local rx = rs[b] + (rs[b + 2] - rs[b]) * f / 4096
    local ry = rs[b + 1] + (rs[b + 3] - rs[b + 1]) * f / 4096
    if back then rx = -rx; ry = ry + 4096 end
    cam.r.x, cam.r.y = raw(rx), raw(ry)
    Camera.SetRotation(cam.r)
  end
end
local function camStep(dt)
  local p = cam.path
  local q = cam.p + p.inc * (dt / 64) / 64
  if p.mode == 0 then
    if q >= ONE then q = ONE; cam.on = false end
  elseif p.mode == 1 then
    while q >= ONE do q = q - ONE end
  else
    while q >= 2 * ONE do q = q - 2 * ONE end
  end
  cam.p = q
  camPlace()
end
function P._create()
  init()
  for _, p in ipairs(list) do if p.auto then startPath(p) end end
end
function P._tick(dt)
  if not byObj then return end
  for _, p in ipairs(list) do
    if p.on then
      p.t = p.t + dt
      local busy = false
      if #p.groups > 0 then
        if p.mode ~= 0 then busy = true
        else
          for _, g in ipairs(p.groups) do if Animation.IsPlaying(g[1]) then busy = true end end
        end
      end
      for _, r in ipairs(p.ag) do
        if r.on then stepAgent(p, r) end
        if r.on then busy = true end
      end
      if not busy and #p.groups + #p.ag > 0 then p.on = false end
    end
  end
  if cam and cam.on then camStep(dt) end
end
function P.Start(x)
  local r = resolve(x)
  if r and r.path then startPath(r.path) end
end
function P.Stop(x)
  local r = resolve(x)
  if r and r.path then stopPath(r.path) end
end
function P.IsRunning(x)
  local r = resolve(x)
  if not r then return false end
  if r.camera then return cam ~= nil and cam.on end
  if r.agent then return r.agent.on end
  return r.path.on
end
function P.GetProgress(x)
  local r = resolve(x)
  if not r then return nil end
  if r.camera then
    if not cam then return nil end
    local q = cam.p
    if q >= ONE then q = 2 * ONE - q end
    return q / (ONE / 100)
  end
  local p = r.path
  if r.agent then
    if p.n < 2 then return 0 end
    return r.agent.idx * 100 / (p.n - 1)
  end
  if r.plain then
    local g = p.groups[r.plain[2]]
    return pct(p.mode, frameOf(p, g), g[2], r.plain[3])
  end
  if #p.groups == 0 and #p.ag > 0 then
    local a = p.ag[1]
    if p.n < 2 then return 0 end
    return a.idx * 100 / (p.n - 1)
  end
  local g = p.groups[1]
  if g then return pct(p.mode, frameOf(p, g), g[2], 0) end
  return pct(p.mode, p.t / 4096, p.lap, 0)
end
function P.SetProgress(x, v)
  local r = resolve(x)
  if not r then return end
  if v < 0 then v = 0 end
  if v > 100 then v = 100 end
  if r.camera then
    if cam then cam.p = v * (ONE / 100); camPlace() end
    return
  end
  local p = r.path
  local function setAgent(a)
    if p.n < 2 then return end
    a.idx = v * (p.n - 1) / 100
    if a.on then moveAgent(p, a) end
  end
  if r.agent then setAgent(r.agent); return end
  local function setGroup(g, off)
    local f = v * g[2] / 100 - off
    if f < 0 then
      if p.mode == 0 then f = 0 elseif p.mode == 1 then f = f + g[2] else f = f + 2 * g[2] end
    end
    if p.on then
      Animation.SetFrame(g[1], f)
      p.t = f * 4096
    else
      g.from, g.at = f, f
    end
  end
  if r.plain then setGroup(p.groups[r.plain[2]], r.plain[3]); return end
  for _, g in ipairs(p.groups) do setGroup(g, 0) end
  for _, a in ipairs(p.ag) do setAgent(a) end
end
function P.RideCamera(x, face)
  local r = resolve(x)
  if not r or not r.path then return end
  local p = r.path
  if p.n == 0 then
    Debug.Log("Path.RideCamera: '" .. p.name .. "' has no camera samples (export with a script that calls RideCamera)")
    return
  end
  Camera.FollowPsxPlayer(false)
  cam = { path = p, p = 0, on = true, face = face ~= false, v = vec(), r = vec() }
  camPlace()
end
function P.StopCamera()
  if not cam then return end
  cam = nil
  Camera.FollowPsxPlayer(true)
end
)LUA";
    for (const PathInfo& p : paths)
        for (const PathInfo::Agent& a : p.agents) {
            std::vector<Vec3> route;
            for (int i = 0; i < kLuaSamples; i++)
                route.push_back(curvePoint(p.curve, float(i) / float(kLuaSamples - 1)));
            b.agentRoutes.push_back({a.name, std::move(route)});
        }
    b.libraryPath = "<paths>/library.lua";
    b.files[b.libraryPath] = L;

    // The host's tick, after the host's own script.
    Object* hostObj = const_cast<Object*>(host->fo->object);
    b.hostUserScript = hostObj->script ? hostObj->script->lua : "";
    b.hostPath = "<paths>/host:" + hostObj->name + ".lua";
    b.files[b.hostPath] = R"LUA(
local __path_onCreate, __path_onUpdate = onCreate, onUpdate
function onCreate(self)
  Path._create()
  if __path_onCreate then return __path_onCreate(self) end
end
function onUpdate(self, dt)
  Path._tick(dt)
  if __path_onUpdate then return __path_onUpdate(self, dt) end
end
)LUA";
    if (!hostObj->script) hostObj->script.emplace();
    hostObj->script->lua = b.hostPath;
    return b;
}

}  // namespace splash
