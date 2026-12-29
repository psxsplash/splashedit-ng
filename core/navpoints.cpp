#include "navpoints.hh"

#include <algorithm>
#include <cmath>
#include <utility>

namespace splash {

// Whether (x, z) is inside the convex outline (either winding), edges included.
static bool insideConvex(const std::vector<Vec3>& poly, float x, float z) {
    int sign = 0;
    for (size_t k = 0; k < poly.size(); k++) {
        const Vec3& a = poly[k];
        const Vec3& b = poly[(k + 1) % poly.size()];
        const float c = (b.x - a.x) * (z - a.z) - (b.z - a.z) * (x - a.x);
        if (std::fabs(c) < 1e-6f) continue;
        const int s = c > 0 ? 1 : -1;
        if (sign == 0)
            sign = s;
        else if (s != sign)
            return false;
    }
    return true;
}

// Grid points (x, z) at spacing `step` (cell centres of a world-aligned grid) inside region `poly`.
static std::vector<std::pair<float, float>> gridIn(const std::vector<Vec3>& poly, float step) {
    std::vector<std::pair<float, float>> out;
    if (poly.size() < 3 || step <= 0) return out;
    float x0 = poly[0].x, x1 = x0, z0 = poly[0].z, z1 = z0;
    for (const Vec3& v : poly) {
        x0 = std::min(x0, v.x), x1 = std::max(x1, v.x);
        z0 = std::min(z0, v.z), z1 = std::max(z1, v.z);
    }
    const long i0 = long(std::floor(x0 / step - 0.5f)), i1 = long(std::ceil(x1 / step - 0.5f));
    const long k0 = long(std::floor(z0 / step - 0.5f)), k1 = long(std::ceil(z1 / step - 0.5f));
    if ((i1 - i0 + 1) * (k1 - k0 + 1) > 100000) return out;
    for (long k = k0; k <= k1; k++)
        for (long i = i0; i <= i1; i++) {
            const float x = (float(i) + 0.5f) * step, z = (float(k) + 0.5f) * step;
            if (insideConvex(poly, x, z)) out.push_back({x, z});
        }
    return out;
}

static size_t pointsAt(const ExportStats& s, float step) {
    size_t n = 0;
    for (const std::vector<Vec3>& poly : s.navOutlines) n += std::max<size_t>(1, gridIn(poly, step).size());
    return n;
}

std::vector<NavPoint> navPoints(const ExportStats& s, int maxPoints, float* spacing) {
    std::vector<NavPoint> out;
    if (spacing) *spacing = 0;
    const size_t regions = std::min(s.navOutlines.size(), s.navInfo.size());
    if (regions == 0) return out;
    float step = 0;
    if (maxPoints > int(regions)) {
        // Start from the step that would spread maxPoints evenly over the
        // regions' bounding area and widen it until the grid fits.
        double area = 0;
        for (size_t r = 0; r < regions; r++) {
            const std::vector<Vec3>& p = s.navOutlines[r];
            for (size_t k = 0; k < p.size(); k++) {
                const Vec3& a = p[k];
                const Vec3& b = p[(k + 1) % p.size()];
                area += double(a.x) * b.z - double(b.x) * a.z;
            }
        }
        area = std::fabs(area) * 0.5;
        float t = float(std::max(0.25, std::sqrt(std::max(area, 1e-6) / maxPoints)));
        for (int i = 0; i < 200 && pointsAt(s, t) > size_t(maxPoints); i++) t *= 1.1f;
        if (pointsAt(s, t) <= size_t(maxPoints)) step = t;
    }
    for (size_t r = 0; r < regions; r++) {
        const ExportStats::NavRegionInfo& info = s.navInfo[r];
        std::vector<std::pair<float, float>> xz = gridIn(s.navOutlines[r], step);
        if (xz.empty()) xz.push_back({info.centroid.x, info.centroid.z});
        for (const auto& [x, z] : xz) out.push_back({int(r), {x, info.planeA * x + info.planeB * z + info.planeD, z}});
    }
    if (spacing) *spacing = step;
    return out;
}

int navRegionUnder(const ExportStats& s, float x, float z, float top) {
    int best = -1;
    float highest = 0;
    for (size_t r = 0; r < std::min(s.navOutlines.size(), s.navInfo.size()); r++) {
        if (s.navOutlines[r].size() < 3 || !insideConvex(s.navOutlines[r], x, z)) continue;
        const ExportStats::NavRegionInfo& info = s.navInfo[r];
        const float y = info.planeA * x + info.planeB * z + info.planeD;
        if (y <= top && (best < 0 || y > highest)) best = int(r), highest = y;
    }
    return best;
}

}  // namespace splash
