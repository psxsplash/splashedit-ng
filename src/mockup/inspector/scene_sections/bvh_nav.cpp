#include "mockup/inspector/scene_sections/scene_sections.h"

namespace mockup {

void bvhSection(SceneInspector& cx) {
    auto& st = cx.st;
    auto& dl = cx.dl;
    auto& y = cx.y;
    auto& x0 = cx.x0;
    auto& x1 = cx.x1;
    auto& stats = cx.stats;
    auto& row = cx.row;
    auto& caption = cx.caption;
    {
        const float stop = y;
        const bool open = section("s_bvh", ImRect(ImVec2(x0, y), ImVec2(x1, y + 34)), icon::layers, color::textDim, "BVH",
                                  false, true, false);
        if (!open) ImGui::PushClipRect(ImVec2(0, 0), ImVec2(0, 0), false);
        y += 34 + space::xs;
        if (stats) {
            int leaves = 0;
            for (const auto& b : stats->bvhBoxes) leaves += b.leaf ? 1 : 0;
            caption(std::to_string(stats->bvhBoxes.size()) + " nodes, " + std::to_string(leaves) + " leaves, depth " +
                        std::to_string(stats->bvhDepth) + ", " + std::to_string(stats->bvhTriangleRefs) + " triangle refs",
                    color::textFaint);
        } else {
            caption("Appears once the scene exports.", color::textFaint);
        }
        ImRect v = row("lbvhshow", "Show in viewport",
                       "Draws the BVH's boxes over the scene, one colour per level; leaves are brighter. psxsplash draws "
                       "only the triangles in boxes the camera can see.");
        const ImRect sw(ImVec2(v.Min.x, v.GetCenter().y - 8), ImVec2(v.Min.x + 30, v.GetCenter().y + 8));
        nameRect("bvh.show", sw);
        if (toggle("bvhshow", sw, st.bvhShow)) st.bvhShow = !st.bvhShow;
        const int maxDepth = stats ? stats->bvhDepth : 0;
        const int shownDepth = stats ? bvhShownDepth(st, *stats) : std::max(st.bvhDepth, 0);
        const ImRect dr = row("lbvhdepth", "Depth", "The deepest level drawn: 0 is the root box around the whole scene.");
        nameRect("bvh.depth", dr);
        float dv = float(shownDepth);
        FieldEdit fe = numberField("bvhdepth", dr, std::to_string(shownDepth).c_str(), nullptr, 0, nullptr, &dv);
        if (fe.changed) st.bvhDepth = std::clamp(int(std::lround(dv)), 0, maxDepth);
        if (!open) {
            ImGui::PopClipRect();
            y = stop + 34 + space::md;
        } else {
            dl->AddRect(ImVec2(x0, stop), ImVec2(x1, y + space::sm), rgb(0xffffff, 10), radius::card);
            y += space::sm + space::md;
        }
    }
}

void navBakeSection(SceneInspector& cx) {
    auto& st = cx.st;
    auto& dl = cx.dl;
    auto& y = cx.y;
    auto& f = cx.f;
    auto& x0 = cx.x0;
    auto& x1 = cx.x1;
    auto& stats = cx.stats;
    auto& lw = cx.lw;
    auto& row = cx.row;
    {
        const float stop = y;
        const bool open = section("s_nav", ImRect(ImVec2(x0, y), ImVec2(x1, y + 34)), icon::user, kind::nav, "Navigation",
                                  false, true, false);
        if (!open) ImGui::PushClipRect(ImVec2(0, 0), ImVec2(0, 0), false);
        y += 34 + space::xs;
        const float lineH = type::caption + 4 + space::xs;
        auto line = [&](const std::string& t, ImU32 col) {
            const float tx = x0 + space::sm + lw;
            const ImVec4 clip(tx, y - 4, x1 - space::sm, y + lineH);
            if (!t.empty()) dl->AddText(f.regular, type::caption, ImVec2(tx, y - 2), col, t.c_str(), nullptr, 0, &clip);
            y += lineH;
        };
        const bool baked = stats && stats->navWanted;
        constexpr int kNavPortalLines = 3;
        line(!stats ? std::string("measuring...")
             : !stats->navWanted
                 ? std::string("no nav bake")
                 : std::to_string(stats->navRegions) + " regions, " + std::to_string(stats->navPortals) + " portals",
             color::textFaint);
        auto sw = [&](const char* id, const char* name, const char* label, const char* tip, bool& v) {
            const ImRect rr = row(id, label, tip);
            const ImRect t(ImVec2(rr.Min.x, rr.GetCenter().y - 8), ImVec2(rr.Min.x + 30, rr.GetCenter().y + 8));
            nameRect(name, t);
            if (toggle(name, t, v)) v = !v;
        };
        sw("lnavshow", "nav.show", "Show in viewport", "Draws each nav region's outline over the scene.", st.navShow);
        sw("lnavlabels", "nav.labels", "Labels", "Names each region R<k> at its centre; click a label to select the region.",
           st.navLabels);
        sw("lnavportals", "nav.portals", "Portals", "Draws the edges the player can cross from one region into the next.",
           st.navPortals);
        const int count = baked ? stats->navRegions : 0;
        const ImRect rr = row("lnavregion", "Region", "The region detailed below; -1 for none.");
        nameRect("nav.region", rr);
        float rv = float(st.navRegion);
        FieldEdit fe = numberField("navregion", rr, st.navRegion < 0 ? "none" : std::to_string(st.navRegion).c_str(), nullptr, 0,
                                   nullptr, &rv);
        if (fe.changed) st.navRegion = std::clamp(int(std::lround(rv)), -1, count - 1);
        const float detailTop = y;
        const splash::ExportStats::NavRegionInfo* info =
            baked && st.navRegion >= 0 && size_t(st.navRegion) < stats->navInfo.size() ? &stats->navInfo[size_t(st.navRegion)]
                                                                                       : nullptr;
        if (info) {
            static const char* const surfaces[] = {"flat", "ramp", "stairs"};
            line("Floor Y " + fmtFixed(info->floorY) + " m", color::textDim);
            line(navRoomName(*stats, *info, false), color::textDim);
            line(std::string("Surface ") + (info->surface >= 0 && info->surface < 3 ? surfaces[info->surface] : "?"), color::textDim);
            line(info->platform ? "Platform" : "", color::textDim);
            // The neighbours, wrapped over kNavPortalLines lines; what does not fit is counted.
            const float wrapW = x1 - space::sm - (x0 + space::sm + lw);
            std::vector<std::string> rows(1, info->portals.empty() ? "No portals" : "Portals ->");
            for (size_t k = 0; k < info->portals.size(); k++) {
                char b[48];
                std::snprintf(b, sizeof b, " R%d (step %+.2f)%s", info->portals[k].neighbor, double(info->portals[k].heightDelta),
                              k + 1 < info->portals.size() ? "," : "");
                if (measure(f.regular, type::caption, (rows.back() + b).c_str()).x > wrapW) {
                    if (rows.size() == size_t(kNavPortalLines)) {
                        rows.back() += " +" + std::to_string(info->portals.size() - k) + " more";
                        break;
                    }
                    rows.emplace_back();
                }
                rows.back() += rows.back().empty() ? b + 1 : b;
            }
            for (int k = 0; k < kNavPortalLines; k++) line(size_t(k) < rows.size() ? rows[size_t(k)] : "", color::textDim);
        } else {
            line(baked ? "Click a label in the viewport." : "", color::textFaint);
            for (int k = 0; k < 3 + kNavPortalLines; k++) line("", 0);
        }
        nameRect("nav.details", ImRect(ImVec2(x0 + space::sm + lw, detailTop), ImVec2(x1 - space::sm, y)));
        if (!open) {
            ImGui::PopClipRect();
            y = stop + 34 + space::md;
        } else {
            dl->AddRect(ImVec2(x0, stop), ImVec2(x1, y + space::sm), rgb(0xffffff, 10), radius::card);
            y += space::sm + space::md;
        }
    }
}

}  // namespace mockup
