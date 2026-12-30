#include "import/internal.hh"

namespace splash {

using namespace importimpl;

std::optional<RgbaImage> decodeRgba(const std::vector<unsigned char>& bytes) {
    RgbaImage px;
    int n;
    unsigned char* d = stbi_load_from_memory(bytes.data(), int(bytes.size()), &px.w, &px.h, &n, 4);
    if (!d) return std::nullopt;
    px.rgba.assign(d, d + size_t(px.w) * px.h * 4);
    stbi_image_free(d);
    return px;
}

void bakeSurfaceDetail(RgbaImage& base, const DetailMaps& maps) {
    // A map at the base's size, resampled (linear data, not sRGB) when it differs.
    std::vector<unsigned char> nbuf, obuf;
    auto sized = [&](const RgbaImage* m, std::vector<unsigned char>& out) -> const unsigned char* {
        if (!m || m->w <= 0 || m->h <= 0) return nullptr;
        if (m->w == base.w && m->h == base.h) return m->rgba.data();
        out.assign(size_t(base.w) * base.h * 4, 0);
        stbir_resize_uint8_linear(m->rgba.data(), m->w, m->h, 0, out.data(), base.w, base.h, 0, STBIR_RGBA);
        return out.data();
    };
    const unsigned char* nm = sized(maps.normal, nbuf);
    const unsigned char* om = sized(maps.occlusion, obuf);
    if (!nm && !om) return;
    const float ll = std::sqrt(0.4f * 0.4f + 0.5f * 0.5f + 1.0f);
    const float L[3] = {-0.4f / ll, 0.5f / ll, 1.0f / ll};
    const int oc = std::clamp(maps.occlusionChannel, 0, 3);
    // x and y encoded 127 or 128 are 0: a flat map must leave the texel exact.
    auto axis = [](unsigned char c) { return c == 127 || c == 128 ? 0.0f : 2.0f * c / 255.0f - 1.0f; };
    for (size_t i = 0; i < size_t(base.w) * base.h; i++) {
        float shade = 1;
        if (nm) {
            const unsigned char* t = nm + i * 4;
            float n[3] = {axis(t[0]) * maps.normalScale, axis(t[1]) * maps.normalScale, 2.0f * t[2] / 255.0f - 1.0f};
            const float len = std::sqrt(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]);
            if (len > 1e-6f) shade = std::clamp((n[0] * L[0] + n[1] * L[1] + n[2] * L[2]) / len / L[2], 0.0f, 1.6f);
        }
        if (om) shade *= 1 + maps.occlusionStrength * (om[i * 4 + oc] / 255.0f - 1);
        if (shade == 1) continue;
        for (int c = 0; c < 3; c++) {
            unsigned char& v = base.rgba[i * 4 + c];
            v = (unsigned char)std::clamp(std::lround(v * shade), 0L, 255L);
        }
    }
}

LostDetailStats bakeLostDetail(RgbaImage& px, const Mesh& hi, const Mesh& lo, const std::vector<int>& submeshes) {
    LostDetailStats st;
    const int w = px.w, h = px.h;
    if (w <= 0 || h <= 0 || px.rgba.size() < size_t(w) * size_t(h) * 4) return st;
    // Up and to the left as seen from the front (+Z): the .mesh mirrors X, so
    // the viewer's left is +X.
    const float ll = std::sqrt(0.4f * 0.4f + 0.5f * 0.5f + 1.0f);
    const Vec3 L{0.4f / ll, 0.5f / ll, 1.0f / ll};
    const size_t texels = size_t(w) * size_t(h);
    std::vector<unsigned char> count(texels, 0);  // `lo` triangles over each texel, up to 255
    std::vector<float> dlo(texels, 0), dhi(texels, 0);
    std::vector<unsigned char> hit(texels, 0);
    // Calls put(texel, unit normal) for each texel centre a triangle of
    // `submeshes` covers. Corners in fixed point (a 256th of a texel), with a
    // tie rule for centres on an edge, so a shared edge is drawn once.
    auto draw = [&](const Mesh& m, auto&& put) {
        if (m.uv.size() != m.positions.size() || m.normals.size() != m.positions.size()) return;
        constexpr int64_t kSub = 256;
        for (int si : submeshes) {
            if (si < 0 || size_t(si) >= m.submeshes.size()) continue;
            const std::vector<int>& sm = m.submeshes[size_t(si)];
            for (size_t i = 0; i + 2 < sm.size(); i += 3) {
                int v[3] = {sm[i], sm[i + 1], sm[i + 2]};
                int64_t X[3], Y[3];
                bool outside = false;
                for (int c = 0; c < 3; c++) {
                    const Vec2 uv = m.uv[size_t(v[c])];
                    if (!(uv.x >= 0 && uv.x <= 1 && uv.y >= 0 && uv.y <= 1)) outside = true;
                    X[c] = std::llround(double(uv.x) * w * kSub);
                    Y[c] = std::llround((1.0 - double(uv.y)) * h * kSub);  // v up, rows down
                }
                if (outside) {
                    st.skippedUv++;
                    continue;
                }
                int64_t area = (X[1] - X[0]) * (Y[2] - Y[0]) - (Y[1] - Y[0]) * (X[2] - X[0]);
                if (area == 0) continue;
                if (area < 0) std::swap(X[1], X[2]), std::swap(Y[1], Y[2]), std::swap(v[1], v[2]), area = -area;
                // Edge e runs from corner e+1 to e+2; a centre exactly on it is
                // inside for one of the two triangles sharing it.
                int64_t bias[3];
                for (int e = 0; e < 3; e++) {
                    const int64_t dx = X[(e + 2) % 3] - X[(e + 1) % 3], dy = Y[(e + 2) % 3] - Y[(e + 1) % 3];
                    bias[e] = dy > 0 || (dy == 0 && dx < 0) ? 0 : -1;
                }
                const int64_t minX = std::min({X[0], X[1], X[2]}), maxX = std::max({X[0], X[1], X[2]});
                const int64_t minY = std::min({Y[0], Y[1], Y[2]}), maxY = std::max({Y[0], Y[1], Y[2]});
                const int x0 = std::max(0, int(std::ceil(double(minX - kSub / 2) / kSub)));
                const int x1 = std::min(w - 1, int(std::floor(double(maxX - kSub / 2) / kSub)));
                const int y0 = std::max(0, int(std::ceil(double(minY - kSub / 2) / kSub)));
                const int y1 = std::min(h - 1, int(std::floor(double(maxY - kSub / 2) / kSub)));
                const Vec3 n0 = m.normals[size_t(v[0])], n1 = m.normals[size_t(v[1])], n2 = m.normals[size_t(v[2])];
                for (int y = y0; y <= y1; y++)
                    for (int x = x0; x <= x1; x++) {
                        const int64_t sx = x * kSub + kSub / 2, sy = y * kSub + kSub / 2;
                        int64_t E[3];
                        bool in = true;
                        for (int e = 0; e < 3 && in; e++) {
                            const int a = (e + 1) % 3, b = (e + 2) % 3;
                            E[e] = (X[b] - X[a]) * (sy - Y[a]) - (Y[b] - Y[a]) * (sx - X[a]);
                            in = E[e] + bias[e] >= 0;
                        }
                        if (!in) continue;
                        const float w0 = float(double(E[0]) / double(area)), w1 = float(double(E[1]) / double(area)),
                                    w2 = float(double(E[2]) / double(area));
                        const Vec3 n{w0 * n0.x + w1 * n1.x + w2 * n2.x, w0 * n0.y + w1 * n1.y + w2 * n2.y,
                                     w0 * n0.z + w1 * n1.z + w2 * n2.z};
                        const float len = std::sqrt(dot(n, n));
                        if (len > 1e-12f) put(size_t(y) * size_t(w) + size_t(x), Vec3{n.x / len, n.y / len, n.z / len});
                    }
            }
        }
    };
    draw(lo, [&](size_t t, Vec3 n) {
        if (count[t] < 255) count[t]++;
        dlo[t] = dot(n, L);
    });
    draw(hi, [&](size_t t, Vec3 n) {
        if (count[t] != 1) return;
        dhi[t] = dot(n, L);
        hit[t] = 1;
    });
    for (size_t t = 0; t < texels; t++) {
        if (count[t] == 0) continue;
        st.covered++;
        if (count[t] > 1) {
            st.overlapped++;
            continue;
        }
        if (!hit[t]) continue;
        st.baked++;
        const float shade = std::clamp(1 + (dhi[t] - dlo[t]) / L.z, 0.0f, 1.6f);
        if (shade == 1) continue;
        for (int c = 0; c < 3; c++) {
            unsigned char& b = px.rgba[t * 4 + size_t(c)];
            b = (unsigned char)std::clamp(std::lround(b * shade), 0L, 255L);
        }
    }
    return st;
}

void bakeSurfaceDetailFile(const fs::path& base, const DetailFiles& maps, const fs::path& out,
                           std::vector<std::string>& warnings) {
    auto read = [](const fs::path& f) -> std::optional<RgbaImage> {
        std::ifstream in(f, std::ios::binary);
        if (!in) return std::nullopt;
        return decodeRgba({std::istreambuf_iterator<char>(in), {}});
    };
    std::optional<RgbaImage> px = read(base);
    if (!px) fail("texture " + projectPath(base.filename()) + " is not a PNG or JPEG image");
    std::optional<RgbaImage> normal, occlusion;
    for (auto [file, map] : {std::pair{&maps.normal, &normal}, std::pair{&maps.occlusion, &occlusion}})
        if (!file->empty() && !(*map = read(*file)))
            warnings.push_back("detail map " + projectPath(file->filename()) +
                               " is not a PNG or JPEG image, it is left out of the texture");
    bakeSurfaceDetail(*px, {normal ? &*normal : nullptr, maps.normalScale, occlusion ? &*occlusion : nullptr,
                            maps.occlusionChannel, maps.occlusionStrength});
    if (!stbi_write_png(projectPath(out).c_str(), px->w, px->h, 4, px->rgba.data(), px->w * 4))
        fail("cannot write " + projectPath(out));
}

}  // namespace splash
