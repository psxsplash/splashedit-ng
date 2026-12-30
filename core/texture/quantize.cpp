#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <stdexcept>

#include "texture/internal.hh"

namespace splash {
namespace texture_detail {

// Floyd-Steinberg error is scaled by this before it spreads. A trade-off, not
// an optimum: on the texstats corpus (tests/README.md) per-texel deltaE rises
// with strength while the blurred deltaE is lowest near 0.9, and texels are
// often magnified on screen, where dither noise shows.
constexpr float kDitherStrength = 0.75f;

float srgbToLinear(float c) { return c <= 0.04045f ? c / 12.92f : std::pow((c + 0.055f) / 1.055f, 2.4f); }
float linearToSrgb(float c) {
    c = std::clamp(c, 0.f, 1.f);
    return c <= 0.0031308f ? c * 12.92f : 1.055f * std::pow(c, 1.f / 2.4f) - 0.055f;
}

float dist2(Lab p, Lab q) {
    float dl = p.l - q.l, da = p.a - q.a, db = p.b - q.b;
    return dl * dl + da * da + db * db;
}

Lab oklab(float r, float g, float b) {
    r = srgbToLinear(r);
    g = srgbToLinear(g);
    b = srgbToLinear(b);
    float l = std::cbrt(0.4122214708f * r + 0.5363325363f * g + 0.0514459929f * b);
    float m = std::cbrt(0.2119034982f * r + 0.6806995451f * g + 0.1073969566f * b);
    float s = std::cbrt(0.0883024619f * r + 0.2817188376f * g + 0.6299787005f * b);
    return {0.2104542553f * l + 0.7936177850f * m - 0.0040720468f * s,
            1.9779984951f * l - 2.4285922050f * m + 0.4505937099f * s,
            0.0259040371f * l + 0.7827717662f * m - 0.8086757660f * s};
}

void oklabToSrgb(Lab c, float& r, float& g, float& b) {
    float l = c.l + 0.3963377774f * c.a + 0.2158037573f * c.b;
    float m = c.l - 0.1055613458f * c.a - 0.0638541728f * c.b;
    float s = c.l - 0.0894841775f * c.a - 1.2914855480f * c.b;
    l = l * l * l, m = m * m * m, s = s * s * s;
    r = linearToSrgb(4.0767416621f * l - 3.3077115913f * m + 0.2309699292f * s);
    g = linearToSrgb(-1.2684380046f * l + 2.6097574011f * m - 0.3413193965f * s);
    b = linearToSrgb(-0.0041960863f * l - 0.7034186147f * m + 1.7076147010f * s);
}

// 5-bit level nearest to an 8-bit-derived channel, and back.
unsigned to5(float c) { return unsigned(std::lround(std::clamp(c, 0.f, 1.f) * 31.f)); }
float expand5(unsigned v) { return float((v * 255 + 15) / 31) / 255.f; }

// An opaque colour as a VRAM word. 0x0000 is the console's transparent
// texel, so black becomes 0x8000: still black, and the set STP bit keeps it
// drawn.
uint16_t opaqueWord(float r, float g, float b) {
    uint16_t v = packVram(uint16_t(to5(r)), uint16_t(to5(g)), uint16_t(to5(b)), false);
    return v == 0 ? 0x8000 : v;
}

Lab wordLab(uint16_t w) { return oklab(expand5(w & 31), expand5((w >> 5) & 31), expand5((w >> 10) & 31)); }

// Palette for the texels in `use` of every input together, at most k entries
// (quantMap then maps each image onto it).
//
// When the sources already fit in k colours once each is rounded to 15 bits,
// the palette is those colours in first-appearance order. Otherwise a k-means
// in OKLab, weighted by the square root of how many texels carry each colour,
// picks the palette (deterministic farthest-point seeding, iterated until the
// assignment is stable) and the result is rounded to 15 bits.
std::vector<uint16_t> quantPalette(const std::vector<QuantInput>& in, int k) {
    size_t n = 0;
    for (const QuantInput& q : in) n += q.img->pixels.size();
    std::vector<uint16_t> palette;

    // Exact case: distinct 15-bit colours in first-appearance order.
    std::vector<bool> seen(0x10000);
    std::vector<uint16_t> exactOrder;
    for (const QuantInput& q : in)
        for (size_t i = 0; i < q.img->pixels.size(); i++) {
            if (!(*q.use)[i]) continue;
            const auto& p = q.img->pixels[i];
            uint16_t word = opaqueWord(p.r, p.g, p.b);
            if (!seen[word]) seen[word] = true, exactOrder.push_back(word);
        }
    if (int(exactOrder.size()) <= k) return exactOrder;

    // Weighted distinct source colours, in OKLab.
    struct Point {
        Lab c;
        float weight;
    };
    std::vector<Point> pts;
    {
        // Colours are equal when their channels compare equal, so -0 and +0
        // are one colour (adding +0 makes -0 +0). Open addressing on the bits.
        struct Slot {
            uint32_t r, g, b;
            int point = -1;
        };
        size_t cap = 16;
        while (cap < 2 * n) cap *= 2;
        std::vector<Slot> table(cap);
        Slot* T = table.data();
        auto bits = [](float f) {
            f += 0.f;
            uint32_t u;
            std::memcpy(&u, &f, 4);
            return u;
        };
        for (const QuantInput& q : in)
            for (size_t i = 0; i < q.img->pixels.size(); i++) {
                if (!(*q.use)[i]) continue;
                const auto& p = q.img->pixels[i];
                uint32_t r = bits(p.r), g = bits(p.g), b = bits(p.b);
                size_t at = (r * 0x9E3779B1u ^ g * 0x85EBCA77u ^ b * 0xC2B2AE3Du) & (cap - 1);
                while (T[at].point >= 0 && !(T[at].r == r && T[at].g == g && T[at].b == b)) at = (at + 1) & (cap - 1);
                if (T[at].point < 0) {
                    T[at] = {r, g, b, int(pts.size())};
                    pts.push_back({oklab(p.r, p.g, p.b), 1.f});
                } else {
                    pts[size_t(T[at].point)].weight += 1.f;
                }
            }
    }
    // Square-root weights: by raw texel count a large flat background takes
    // most of a 16-entry palette and a small saturated detail (a face, a logo)
    // goes grey. Corpus mean deltaE is the same within 0.01 at 1.0 and 0.5.
    for (auto& p : pts) p.weight = std::sqrt(p.weight);

    // The hot loops below use raw pointers and spell dist2 out (the same
    // expression, so the same rounding): unoptimised builds pay a call for
    // every vector index and every dist2.
    const size_t np = pts.size();
    const Point* P = pts.data();
    std::vector<Lab> centres;
    std::vector<float> nearest(np, INFINITY);
    float* nearD = nearest.data();
    // Farthest-point seeding: the next centre is the colour with the largest
    // weight x distance to the centres so far (first such in order). Each pass
    // folds the newest centre into the distances and finds the next pick.
    size_t next = 0;
    {
        size_t heaviest = 0;
        for (size_t i = 1; i < np; i++)
            if (P[i].weight > P[heaviest].weight) heaviest = i;
        centres.push_back(P[heaviest].c);
        float bestScore = -1;
        for (size_t i = 0; i < np; i++) {
            nearD[i] = dist2(P[i].c, centres[0]);
            float s = P[i].weight * nearD[i];
            if (s > bestScore) bestScore = s, next = i;
        }
    }
    while (int(centres.size()) < k) {
        const Lab c = P[next].c;
        centres.push_back(c);
        if (int(centres.size()) == k) break;
        float bestScore = -1;
        next = 0;
        for (size_t i = 0; i < np; i++) {
            float dl = P[i].c.l - c.l;
            if (dl * dl < nearD[i]) {  // else dist2 >= dl^2 >= nearD: the min stays
                float da = P[i].c.a - c.a, db = P[i].c.b - c.b;
                float d = dl * dl + da * da + db * db;
                if (d < nearD[i]) nearD[i] = d;
            }
            float s = P[i].weight * nearD[i];
            if (s > bestScore) bestScore = s, next = i;
        }
    }

    // Lloyd iterations. Each point is assigned the centre a full scan would
    // pick (nearest, ties to the lowest index), but most points skip the scan:
    // Hamerly bounds, an upper bound on the distance to the assigned centre
    // and a lower bound on the distance to every other one, kept in double
    // and moved by how far the centres moved. A point whose bounds are apart
    // by far more than float dist2's rounding cannot change centre.
    constexpr double kSlack = 1e-3;
    std::vector<int> assignV(np, -1);
    std::vector<double> upperV(np, 0), lowerV(np, 0);
    int* assign = assignV.data();
    double* upper = upperV.data();
    double* lower = lowerV.data();
    const size_t kk = size_t(k);
    std::vector<Lab> before(kk), sumV(kk);
    std::vector<float> weightV(kk);
    std::vector<double> movedV(kk), halfV(kk);
    for (int iter = 0; iter < 100; iter++) {
        bool changed = false;
        NearestSearch search(centres);
        const Lab* C = centres.data();
        // Half the distance from each centre to its nearest other centre: a
        // point closer than that to its centre is closer to it than to any
        // other (triangle inequality).
        double* half = halfV.data();
        for (size_t j = 0; j < kk; j++) {
            float m = INFINITY;
            for (size_t o = 0; o < kk; o++)
                if (o != j) m = std::min(m, dist2(C[j], C[o]));
            half[j] = std::sqrt(double(m)) * (1 - 1e-5) / 2;
        }
        for (size_t i = 0; i < np; i++) {
            if (assign[i] >= 0) {
                double bound = std::max(lower[i], half[assign[i]]);
                if (upper[i] * (1 + kSlack) < bound) continue;
                const Lab& c = C[assign[i]];
                float dl = P[i].c.l - c.l, da = P[i].c.a - c.a, db = P[i].c.b - c.b;
                upper[i] = std::sqrt(double(dl * dl + da * da + db * db)) * (1 + 1e-5);
                if (upper[i] * (1 + kSlack) < bound) continue;
            }
            float bd, sd;
            int best = search.find(P[i].c, bd, sd);
            upper[i] = std::sqrt(double(bd)) * (1 + 1e-5);
            lower[i] = std::sqrt(double(sd)) * (1 - 1e-5);
            if (assign[i] != best) assign[i] = best, changed = true;
        }
        if (!changed) break;
        before = centres;
        Lab* sum = sumV.data();
        float* weight = weightV.data();
        for (size_t j = 0; j < kk; j++) sum[j] = Lab{}, weight[j] = 0.f;
        for (size_t i = 0; i < np; i++) {
            Lab& s = sum[assign[i]];
            float w = P[i].weight;
            s.l = s.l + P[i].c.l * w, s.a = s.a + P[i].c.a * w, s.b = s.b + P[i].c.b * w;
            weight[assign[i]] += w;
        }
        for (size_t j = 0; j < kk; j++)
            if (weight[j] > 0) centres[j] = sum[j] * (1.f / weight[j]);
        // An empty cluster moves to the worst-served colour, by the distances
        // to the centres the points were just assigned.
        if (std::find(weightV.begin(), weightV.end(), 0.f) != weightV.end())
            for (size_t i = 0; i < np; i++) nearD[i] = dist2(P[i].c, before[size_t(assign[i])]);
        for (size_t j = 0; j < kk; j++) {
            if (weight[j] > 0) continue;
            size_t worst = 0;
            for (size_t i = 1; i < np; i++)
                if (P[i].weight * nearD[i] > P[worst].weight * nearD[worst]) worst = i;
            centres[j] = P[worst].c;
            nearD[worst] = 0;
        }

        // Hamerly: a point's lower bound drops by the most any other centre
        // moved.
        double* moved = movedV.data();
        size_t most = 0;
        double maxMove = 0, nextMove = 0;
        for (size_t j = 0; j < kk; j++) {
            moved[j] = std::sqrt(double(dist2(before[j], centres[j]))) * (1 + 1e-5) + 1e-12;
            if (moved[j] > maxMove)
                nextMove = maxMove, maxMove = moved[j], most = j;
            else if (moved[j] > nextMove)
                nextMove = moved[j];
        }
        for (size_t i = 0; i < np; i++) {
            upper[i] += moved[assign[i]];
            lower[i] -= size_t(assign[i]) == most ? nextMove : maxMove;
        }
    }

    // Round to 15 bits. Two centres can land on one word; the freed slot
    // goes to the colour the rounded palette serves worst.
    std::vector<Lab> palLab;
    auto addWord = [&](uint16_t word) {
        if (std::find(palette.begin(), palette.end(), word) != palette.end()) return false;
        palette.push_back(word);
        palLab.push_back(wordLab(word));
        return true;
    };
    for (const Lab& c : centres) {
        float r, g, b;
        oklabToSrgb(c, r, g, b);
        addWord(opaqueWord(r, g, b));
    }
    // Each point's distance to the rounded palette so far, kept up to date as
    // words are added (a min, so the same whatever order it is taken in).
    std::vector<float> palDist;
    size_t palDone = 0;
    while (int(palette.size()) < k) {
        if (palDist.empty()) {
            NearestSearch search(palLab);
            palDist.resize(pts.size());
            for (size_t i = 0; i < pts.size(); i++) search.find(pts[i].c, palDist[i]);
        } else {
            for (size_t j = palDone; j < palLab.size(); j++)
                for (size_t i = 0; i < pts.size(); i++) {
                    float dl = pts[i].c.l - palLab[j].l;
                    if (dl * dl < palDist[i]) palDist[i] = std::min(palDist[i], dist2(pts[i].c, palLab[j]));
                }
        }
        palDone = palLab.size();
        size_t worst = 0;
        float worstScore = -1;
        for (size_t i = 0; i < pts.size(); i++) {
            float d = palDist[i];
            if (pts[i].weight * d > worstScore) worstScore = pts[i].weight * d, worst = i;
        }
        float r, g, b;
        oklabToSrgb(pts[worst].c, r, g, b);
        if (!addWord(opaqueWord(r, g, b))) break;  // nothing left that rounds to a new word
    }
    return palette;
}

// Every texel in `use` mapped onto `palette` ([y * w + x], y bottom-up; -1 =
// not used). When the palette holds each texel's own 15-bit colour (the exact
// case of quantPalette) every texel gets it, no dithering; otherwise the
// texels are error-diffused onto the palette in serpentine order.
std::vector<int> quantMap(const Image& img, const std::vector<bool>& use, const std::vector<uint16_t>& palette) {
    int w = img.width, h = img.height;
    size_t n = size_t(w) * h;
    std::vector<int> indices(n, -1);
    std::vector<int> exact(0x10000, -1);  // word -> palette slot
    for (size_t j = 0; j < palette.size(); j++)
        if (exact[palette[j]] < 0) exact[palette[j]] = int(j);
    bool allExact = true;
    for (size_t i = 0; i < n && allExact; i++) {
        if (!use[i]) continue;
        const auto& p = img.pixels[i];
        indices[i] = exact[opaqueWord(p.r, p.g, p.b)];
        allExact = indices[i] >= 0;
    }
    if (allExact) return indices;
    indices.assign(n, -1);

    // Error diffusion onto the rounded palette.
    std::vector<Lab> palLab;
    for (uint16_t word : palette) palLab.push_back(wordLab(word));
    NearestSearch palSearch(palLab);
    std::vector<Lab> lab(n);
    for (size_t i = 0; i < n; i++)
        if (use[i]) lab[i] = oklab(img.pixels[i].r, img.pixels[i].g, img.pixels[i].b);
    for (int y = 0; y < h; y++) {
        bool rtl = y & 1;
        for (int s = 0; s < w; s++) {
            int x = rtl ? w - 1 - s : s;
            size_t i = size_t(y) * w + x;
            if (!use[i]) continue;
            float bd;
            int best = palSearch.find(lab[i], bd);
            indices[i] = best;
            Lab err = (lab[i] - palLab[size_t(best)]) * kDitherStrength;
            int fwd = rtl ? -1 : 1;
            auto spread = [&](int dx, int dy, float f) {
                int nx = x + dx, ny = y + dy;
                if (nx < 0 || nx >= w || ny >= h) return;
                size_t j = size_t(ny) * w + nx;
                if (use[j]) lab[j] = lab[j] + err * f;
            };
            spread(fwd, 0, 7.f / 16.f);
            spread(-fwd, 1, 3.f / 16.f);
            spread(0, 1, 5.f / 16.f);
            spread(fwd, 1, 1.f / 16.f);
        }
    }
    return indices;
}

}  // namespace texture_detail
}  // namespace splash
