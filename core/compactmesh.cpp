#include "compactmesh.hh"

#include <algorithm>
#include <array>
#include <cstring>
#include <map>
#include <utility>

namespace splash {

namespace {

// Tri: positions at 0, normal at 18, colours at 24, UVs at 36, the texture page
// to the flags (tpage, clutX, clutY, flags) at 44.
constexpr size_t kPosition = 6, kNormal = 18, kColours = 24, kUvs = 36, kUvBytes = 6, kMaterial = 44;
constexpr size_t kHeader = 12, kRecord = 8, kColour = 4;
constexpr size_t kWord = 4;  // references count words from the mesh's start
constexpr size_t kMaxRef = 0xffff;
// The bytes beside the colours and the third UV, not 0 in a triangle with a
// normal for each corner (normals12 in splashpack/internal.hh).
constexpr std::array<size_t, 5> kSpare = {27, 31, 35, 42, 43};

void u16(std::vector<uint8_t>& out, size_t v) {
    out.push_back(uint8_t(v));
    out.push_back(uint8_t(v >> 8));
}
size_t rd16(const uint8_t* p) { return size_t(p[0]) | size_t(p[1]) << 8; }
size_t rd32(const uint8_t* p) { return rd16(p) | rd16(p + 2) << 16; }

// Records in the order they first appear, each once.
template <typename Record>
class Table {
  public:
    size_t add(const Record& r) {
        const auto [it, fresh] = index_.try_emplace(r, records_.size());
        if (fresh) records_.push_back(r);
        return it->second;
    }
    const std::vector<Record>& records() const { return records_; }
    size_t size() const { return records_.size(); }

  private:
    std::map<Record, size_t> index_;
    std::vector<Record> records_;
};

template <size_t N>
std::array<uint8_t, N> take(const uint8_t* p) {
    std::array<uint8_t, N> a;
    std::copy(p, p + N, a.begin());
    return a;
}
using Six = std::pair<std::array<uint8_t, 6>, size_t>;  // 6 bytes and the index of a colour or a material

}  // namespace

std::vector<uint8_t> compactMesh(const uint8_t* tris, size_t count, bool normals) {
    if (count == 0 || count > 0xffff) return {};
    Table<Six> corners, faces;
    Table<std::array<uint8_t, kRecord>> materials;
    Table<std::array<uint8_t, kColour>> colours;
    std::vector<std::array<size_t, 4>> refs(count);
    for (size_t i = 0; i < count; i++) {
        const uint8_t* t = tris + kTriBytes * i;
        if (std::any_of(kSpare.begin(), kSpare.end(), [t](size_t b) { return t[b] != 0; })) return {};
        for (size_t c = 0; c < 3; c++)
            refs[i][c] = corners.add(
                {take<kPosition>(t + kPosition * c), colours.add(take<kColour>(t + kColours + kColour * c))});
        refs[i][3] = faces.add({take<kUvBytes>(t + kUvs), materials.add(take<kRecord>(t + kMaterial))});
    }
    const size_t cornersAt = kHeader + kRecord * count, facesAt = cornersAt + kRecord * corners.size(),
                 materialsAt = facesAt + kRecord * faces.size(), coloursAt = materialsAt + kRecord * materials.size(),
                 normalsAt = coloursAt + kColour * colours.size(), size = normalsAt + (normals ? kPosition * count : 0);
    if (normalsAt / kWord > kMaxRef || size >= kTriBytes * count) return {};
    std::vector<uint8_t> out;
    out.reserve(size);
    const auto ref = [&out](size_t array, size_t record, size_t index) { u16(out, (array + record * index) / kWord); };
    for (size_t n : {count, corners.size(), faces.size(), materials.size(), colours.size(), normals ? count : 0})
        u16(out, n);
    for (const auto& r : refs) {
        for (size_t c = 0; c < 3; c++) ref(cornersAt, kRecord, r[c]);
        ref(facesAt, kRecord, r[3]);
    }
    for (const auto& [position, colour] : corners.records()) {
        out.insert(out.end(), position.begin(), position.end());
        ref(coloursAt, kColour, colour);
    }
    for (const auto& [uvs, material] : faces.records()) {
        out.insert(out.end(), uvs.begin(), uvs.end());
        ref(materialsAt, kRecord, material);
    }
    for (const auto& m : materials.records()) out.insert(out.end(), m.begin(), m.end());
    for (const auto& c : colours.records()) out.insert(out.end(), c.begin(), c.end());
    for (size_t i = 0; normals && i < count; i++) {
        const uint8_t* normal = tris + kTriBytes * i + kNormal;
        out.insert(out.end(), normal, normal + kPosition);
    }
    return out;
}

std::vector<uint8_t> expandCompactMesh(const uint8_t* mesh, size_t size) {
    if (size < kHeader) return {};
    const size_t count = rd16(mesh), normalCount = rd16(mesh + 10);
    const size_t cornersAt = kHeader + kRecord * count, facesAt = cornersAt + kRecord * rd16(mesh + 2),
                 materialsAt = facesAt + kRecord * rd16(mesh + 4), coloursAt = materialsAt + kRecord * rd16(mesh + 6),
                 normalsAt = coloursAt + kColour * rd16(mesh + 8);
    if (normalsAt + kPosition * normalCount > size || (normalCount && normalCount != count)) return {};
    bool ok = true;
    // What the reference at `at` points to, which has to be a record of the array from `from` to `to`.
    const auto follow = [&](const uint8_t* at, size_t from, size_t to, size_t record) {
        const size_t offset = rd16(at) * kWord;
        ok = ok && offset >= from && offset < to && (offset - from) % record == 0;
        return mesh + (ok ? offset : 0);
    };
    std::vector<uint8_t> out(kTriBytes * count, 0);
    for (size_t i = 0; i < count && ok; i++) {
        uint8_t* t = &out[kTriBytes * i];
        const uint8_t* refs = mesh + kHeader + kRecord * i;
        for (size_t c = 0; c < 3; c++) {
            const uint8_t* corner = follow(refs + 2 * c, cornersAt, facesAt, kRecord);
            std::memcpy(t + kPosition * c, corner, kPosition);
            std::memcpy(t + kColours + kColour * c, follow(corner + kPosition, coloursAt, normalsAt, kColour), kColour);
        }
        if (normalCount) std::memcpy(t + kNormal, mesh + normalsAt + kPosition * i, kPosition);
        const uint8_t* face = follow(refs + 6, facesAt, materialsAt, kRecord);
        std::memcpy(t + kUvs, face, kUvBytes);
        std::memcpy(t + kMaterial, follow(face + kUvBytes, materialsAt, coloursAt, kRecord), kRecord);
    }
    if (!ok) return {};
    return out;
}

std::vector<uint8_t> packTriangles(const std::vector<uint8_t>& pack, size_t objectOffset) {
    // GameObject: the mesh's offset at 0, the triangle count at 52, flags at 56.
    if (objectOffset + 60 > pack.size()) return {};
    const uint8_t* object = &pack[objectOffset];
    const size_t mesh = rd32(object), bytes = kTriBytes * rd16(object + 52);
    if (mesh == 0 || mesh >= pack.size()) return {};
    if (rd32(object + 56) & kCompactMeshFlag) {
        std::vector<uint8_t> tris = expandCompactMesh(&pack[mesh], pack.size() - mesh);
        return tris.size() == bytes ? tris : std::vector<uint8_t>{};
    }
    if (mesh + bytes > pack.size()) return {};
    return {pack.begin() + ptrdiff_t(mesh), pack.begin() + ptrdiff_t(mesh + bytes)};
}

}  // namespace splash
