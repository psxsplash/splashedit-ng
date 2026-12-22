// Places the player can stand, spread over an export's nav regions.
#pragma once

#include <vector>

#include "splashpack.hh"

namespace splash {

struct NavPoint {
    int region = 0;  // index into ExportStats::navOutlines
    Vec3 at;         // on the region's floor, world units, Y up
};

// Up to `maxPoints` points on a world-aligned grid at least 0.25 m apart (the
// step goes to `spacing`), and at least one per region, so there are more when
// the regions outnumber `maxPoints` (spacing 0 then).
std::vector<NavPoint> navPoints(const ExportStats& s, int maxPoints, float* spacing = nullptr);

// The nav region under (x, z) with the highest floor no higher than `top`, or
// -1: the player's own for their head's height, psxsplash's
// NavRegionSystem::findRegion for anything above them all.
int navRegionUnder(const ExportStats& s, float x, float z, float top);

}  // namespace splash
