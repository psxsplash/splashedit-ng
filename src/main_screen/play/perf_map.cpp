#include "main_screen/main_screen_internal.h"

// Build > Performance Map (editor/perfmap.hh): a Play that boots
// psxsplash-profiler with perfmap.pos in the Play folder, collects the
// engine's "psxsplash: perf ..." lines and paints the render time per nav
// region and per point over the Scene view, with a legend.

namespace mainscreen {

namespace {
constexpr int kMaxPoints = 64;  // 64 points x 4 facings x 6 frames: about a minute in Redux
}

editor::PlayTools perfMapTools(editor::PlayTools eff) {
    eff.psxsplash = editor::profilerEngine(eff.psxsplash);
    eff.overlayPerf = eff.overlayRooms = false;
    eff.bootLogo = true;  // engineFor then boots the profiler build itself
    return eff;
}

void startPerfMap(State& st, const editor::Document& doc) {
    State::Play& p = st.play;
    if (p.build.valid()) return;
    if (p.tools.players >= 2) {
        notify(st, "Performance Map runs on one console: set Players to 1 Console first", true);
        return;
    }
    if (p.cons[0].emu.running()) stopPlay(p);
    st.perfMap.asked = true;
    togglePlay(st, doc);
    if (!p.build.valid())
        st.perfMap.asked = false;  // Play did not start (tools missing, scripts unsaved)
    else
        st.perfMap.status = "Building the scene";
}

bool beginPerfMap(State& st, const editor::Document& doc, const splash::ExportResult& r, const editor::PlayTools& eff) {
    State::Play& p = st.play;
    State::PerfMap& m = st.perfMap;
    std::error_code ec;
    const std::filesystem::path engine = editor::engineFor(eff);
    if (!std::filesystem::is_regular_file(engine, ec)) {
        p.message = "Performance Map needs the profiler build of psxsplash, not found: " + utf8(engine) +
                    ". Build psxsplash with PROFILER=1 and put it there as " + utf8(engine.filename()) + ".";
        m.status = "No profiler engine";
        scriptLine(nullptr, "perfmap: no engine " + utf8(engine.filename()));
        return false;
    }
    if (p.reloadIndex != 0) {
        p.message =
            "Performance Map walks the first scene in the build list, and the open scene is not first. "
            "Open that scene, or put this one first in the build list.";
        m.status = "Not the first scene";
        return false;
    }
    float step = 0;
    std::vector<editor::PerfMapPoint> pts = editor::perfMapPoints(r.stats, kMaxPoints, &step);
    if (pts.empty()) {
        p.message = "Performance Map walks the nav mesh, and this scene has none: add a Player or a Navigation object.";
        m.status = "No nav regions";
        scriptLine(nullptr, "perfmap: no nav regions");
        return false;
    }
    const editor::PerfMapLayout layout;
    std::string err;
    if (!editor::writePerfMapFile(playDir(), editor::perfMapFile(pts, layout), &err)) {
        p.message = err;
        m.status = err;
        return false;
    }
    m.points = std::move(pts);
    m.outlines = r.stats.navOutlines;
    m.spacing = step;
    m.run = editor::PerfMapRun();
    m.result = editor::PerfMapResult();
    m.sceneId = doc.loadId();
    m.yaws = layout.yaws;
    m.walking = true;
    m.show = true;
    m.reported = -1;
    m.status = "Waiting for the engine";
    char buf[160];
    std::snprintf(buf, sizeof buf, "perfmap: walk points %zu regions %zu step %.2f yaws %d", m.points.size(),
                  m.outlines.size(), double(step), layout.yaws);
    scriptLine(nullptr, buf);
    return true;
}

static void finishPerfMap(State& st, bool stopped) {
    State::PerfMap& m = st.perfMap;
    m.walking = false;
    m.result = editor::aggregatePerfMap(m.points, m.run.poses, int(m.outlines.size()));
    const std::string range = m.result.empty()
                                  ? std::string()
                                  : "min " + std::to_string(m.result.min) + " median " +
                                        std::to_string(m.result.median) + " max " + std::to_string(m.result.max);
    if (m.run.state == editor::PerfMapRun::Finished) {
        m.status = "Done: " + std::to_string(m.points.size()) + " points, " + std::to_string(m.yaws) + " facings each";
        scriptLine(nullptr, "perfmap: done poses " + std::to_string(m.result.poses) + " " + range);
        notify(st, "Performance Map done: " + std::to_string(m.points.size()) + " points painted on the Scene view",
               false);
    } else if (m.run.state == editor::PerfMapRun::Failed) {
        m.status = "Failed: " + m.run.error;
        scriptLine(nullptr, "perfmap: failed " + m.run.error);
        notify(st, "Performance Map: " + m.run.error, true);
    }
    // The map is what the run is for: Play ends with the walk, and the Scene
    // view shows the result.
    if (!stopped && st.play.cons[0].emu.running()) stopPlay(st.play);
    if (m.run.done()) return;
    if (stopped) {
        m.status = "Stopped after " + std::to_string(m.run.poses.size()) + " poses";
        scriptLine(nullptr, "perfmap: stopped poses " + std::to_string(m.run.poses.size()));
    }
}

void perfMapLine(State& st) {
    State::PerfMap& m = st.perfMap;
    if (m.run.done()) {
        finishPerfMap(st, false);
        return;
    }
    // The map fills in as the poses arrive.
    m.result = editor::aggregatePerfMap(m.points, m.run.poses, int(m.outlines.size()));
    const int total = int(m.points.size()) * std::max(1, m.yaws);
    if (m.run.state == editor::PerfMapRun::Walking)
        m.status = "Walking: pose " + std::to_string(m.run.poses.size()) + " of " + std::to_string(total);
}

void perfMapPlayEnded(State& st) {
    if (st.perfMap.walking) finishPerfMap(st, true);
}

static ImU32 heat(int64_t us, const editor::PerfMapResult& r, unsigned a) {
    uint8_t cr, cg, cb;
    editor::perfMapRamp(editor::perfMapLevel(us, r.paintMin, r.paintMax), &cr, &cg, &cb);
    return IM_COL32(cr, cg, cb, a);
}

void perfMapOverlay(ImDrawList* dl, viewport::Ps1View& view, ImVec2 mn, ImVec2 sz, State& st,
                    const editor::Document& doc) {
    State::PerfMap& m = st.perfMap;
    if (!m.show || m.result.empty() || m.sceneId != doc.loadId()) return;
    const editor::PerfMapResult& r = m.result;
    int regions = 0, points = 0;
    for (size_t i = 0; i < m.outlines.size() && i < r.regionRender.size(); i++) {
        if (r.regionRender[i] < 0 || m.outlines[i].size() < 3) continue;
        std::vector<ImVec2> p(m.outlines[i].size());
        bool ok = true;
        for (size_t k = 0; k < p.size() && ok; k++) ok = view.project(toGl(m.outlines[i][k]), mn, sz, &p[k]);
        if (!ok) continue;
        dl->AddConvexPolyFilled(p.data(), int(p.size()), heat(r.regionRender[i], r, 120));
        dl->AddPolyline(p.data(), int(p.size()), heat(r.regionRender[i], r, 230), ImDrawFlags_Closed, 1.2f);
        regions++;
    }
    for (size_t i = 0; i < m.points.size() && i < r.pointRender.size(); i++) {
        ImVec2 c;
        if (r.pointRender[i] < 0 || !view.project(toGl(m.points[i].at), mn, sz, &c)) continue;
        const bool worst = int(i) == r.worstPoint;
        dl->AddCircleFilled(c, worst ? 6.5f : 4.5f, heat(r.pointRender[i], r, 255));
        dl->AddCircle(c, worst ? 6.5f : 4.5f, worst ? rgb(0xffffff) : rgb(0x0e1014, 220), 0, worst ? 2.f : 1.2f);
        points++;
    }

    // The legend, bottom right of the view (bottom left has the video mode
    // chip): the ramp over the painted values (each point's worst facing),
    // then min / median / max over every pose.
    Fonts& f = fonts();
    const float w = 280, h = 108, pad = 10;
    const ImRect box(ImVec2(mn.x + sz.x - pad - w, mn.y + sz.y - h - pad),
                     ImVec2(mn.x + sz.x - pad, mn.y + sz.y - pad));
    nameRect("perfmap.legend", box);
    dl->AddRectFilled(box.Min, box.Max, rgb(0x0e1014, 225), 6.f);
    dl->AddRect(box.Min, box.Max, rgb(0x3a3f4a), 6.f);
    float y = box.Min.y + 8;
    dl->AddText(f.medium, type::caption, ImVec2(box.Min.x + 10, y), rgb(0xe8eaed),
                "Render time per frame, worst facing");
    y += 18;
    const float x0 = box.Min.x + 10, x1 = box.Max.x - 10;
    constexpr int kSteps = 48;
    for (int k = 0; k < kSteps; k++) {
        uint8_t cr, cg, cb;
        editor::perfMapRamp((float(k) + 0.5f) / kSteps, &cr, &cg, &cb);
        const float a = x0 + (x1 - x0) * float(k) / kSteps, b = x0 + (x1 - x0) * float(k + 1) / kSteps;
        dl->AddRectFilled(ImVec2(a, y), ImVec2(b + 0.5f, y + 10), IM_COL32(cr, cg, cb, 255));
    }
    y += 14;
    const std::string lo = editor::perfMapMs(r.paintMin), hi = editor::perfMapMs(r.paintMax);
    dl->AddText(f.medium, type::caption, ImVec2(x0, y), rgb(0xb8bcc4), lo.c_str());
    dl->AddText(f.medium, type::caption, ImVec2(x1 - measure(f.medium, type::caption, hi.c_str()).x, y), rgb(0xb8bcc4),
                hi.c_str());
    y += 18;
    char all[128];
    std::snprintf(all, sizeof all, "%d poses: min %.1f, median %.1f, max %.1f ms", r.poses, r.min / 1000.0,
                  r.median / 1000.0, r.max / 1000.0);
    dl->AddText(f.medium, type::caption, ImVec2(x0, y), rgb(0xffffff), all);
    y += 18;
    dl->AddText(f.medium, type::caption, ImVec2(x0, y), rgb(0x8a8f99), m.status.c_str());

    if (namedRectsOn() && int(r.poses) != m.reported) {
        m.reported = r.poses;
        std::printf("perfmap: painted regions %d points %d poses %d\n", regions, points, r.poses);
        std::fflush(stdout);
    }
}

}  // namespace mainscreen
