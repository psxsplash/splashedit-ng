#pragma once
// Internals shared by the texture translation units (quantize, convert,
// palette sidecars).
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <vector>

#include "texture.hh"

namespace splash {
namespace texture_detail {

constexpr float kCutoutAlpha = 0.5f;

struct Lab {
    float l = 0, a = 0, b = 0;
    friend Lab operator+(Lab p, Lab q) { return {p.l + q.l, p.a + q.a, p.b + q.b}; }
    friend Lab operator-(Lab p, Lab q) { return {p.l - q.l, p.a - q.a, p.b - q.b}; }
    friend Lab operator*(Lab p, float s) { return {p.l * s, p.a * s, p.b * s}; }
};

Lab oklab(float r, float g, float b);
unsigned to5(float c);
float expand5(unsigned v);
uint16_t opaqueWord(float r, float g, float b);
Lab wordLab(uint16_t w);

// Nearest-colour search over a set of OKLab centres, sorted by L so a search
// can stop once the lightness gap alone is too far. It returns exactly what a
// scan of every centre in index order with dist2 returns: the smallest
// distance, ties to the lowest index. Pruning only skips a centre when
// (p.l - c.l)^2, a lower bound of its float dist2 (adding non-negative floats
// never goes down), is already greater than the bound.
class NearestSearch {
  public:
    explicit NearestSearch(const std::vector<Lab>& centres) : sorted_(centres.size()) {
        for (size_t j = 0; j < sorted_.size(); j++) sorted_[j] = {centres[j], int(j)};
        std::sort(sorted_.begin(), sorted_.end(), [](const Entry& a, const Entry& b) {
            return a.c.l < b.c.l || (a.c.l == b.c.l && a.index < b.index);
        });
    }

    // Index of the nearest centre and its dist2; with `second`, also the
    // smallest dist2 among the other centres (INFINITY if there is none).
    // Written with raw pointers and dist2 spelled out (same expression, same
    // rounding) so it stays quick in unoptimised builds too.
    int find(Lab p, float& bd) const { return search<false>(p, bd, nullptr); }
    int find(Lab p, float& bd, float& second) const { return search<true>(p, bd, &second); }

  private:
    template <bool kSecond>
    int search(Lab p, float& bd, float* second) const {
        const Entry* e = sorted_.data();
        size_t n = sorted_.size();
        size_t lo = 0, hi = n;  // first entry with l >= p.l
        while (lo < hi) {
            size_t mid = (lo + hi) / 2;
            if (e[mid].c.l < p.l)
                lo = mid + 1;
            else
                hi = mid;
        }
        int best = -1;
        float b = INFINITY, sd = INFINITY;
        size_t up = lo, down = lo;  // next up is e[up], next down is e[down - 1]
        bool goingUp = up < n, goingDown = down > 0;
        while (goingUp || goingDown) {
            for (int side = 0; side < 2; side++) {
                const Entry* c;
                if (side == 0) {
                    if (!goingUp) continue;
                    c = &e[up];
                } else {
                    if (!goingDown) continue;
                    c = &e[down - 1];
                }
                float dl = p.l - c->c.l;
                if (dl * dl > (kSecond ? sd : b)) {
                    // dist2 >= dl^2, and dl only grows further out this side.
                    if (side == 0)
                        goingUp = false;
                    else
                        goingDown = false;
                    continue;
                }
                float da = p.a - c->c.a, db = p.b - c->c.b;
                float d = dl * dl + da * da + db * db;
                if (d < b || (d == b && c->index < best)) {
                    if (b < sd) sd = b;
                    b = d, best = c->index;
                } else if (d < sd) {
                    sd = d;
                }
                if (side == 0)
                    goingUp = ++up < n;
                else
                    goingDown = --down > 0;
            }
        }
        bd = b;
        if (kSecond) *second = sd;
        return best;
    }

    struct Entry {
        Lab c;
        int index;
    };
    std::vector<Entry> sorted_;
};

// The texels of one image a palette is built over.
struct QuantInput {
    const Image* img;
    const std::vector<bool>* use;
};

std::vector<uint16_t> quantPalette(const std::vector<QuantInput>& in, int k);
std::vector<int> quantMap(const Image& img, const std::vector<bool>& use, const std::vector<uint16_t>& palette);

}  // namespace texture_detail
}  // namespace splash
