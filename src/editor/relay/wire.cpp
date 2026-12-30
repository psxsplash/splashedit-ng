#include <algorithm>
#include <chrono>
#include <cstring>

#include "editor/relay.hh"
#include "editor/relay/internal.hh"

namespace editor::relay {

// ---- little-endian helpers ----

static void put16(std::vector<uint8_t>& b, uint16_t v) {
    b.push_back(uint8_t(v));
    b.push_back(uint8_t(v >> 8));
}
static void put32(std::vector<uint8_t>& b, uint32_t v) {
    for (int i = 0; i < 4; ++i) b.push_back(uint8_t(v >> (8 * i)));
}
uint16_t get16(const uint8_t* p) { return uint16_t(p[0] | (p[1] << 8)); }
uint32_t get32(const uint8_t* p) {
    return uint32_t(p[0]) | uint32_t(p[1]) << 8 | uint32_t(p[2]) << 16 | uint32_t(p[3]) << 24;
}

std::string packetTypeName(uint8_t type) {
    static const char* names[] = {"Hello", "HelloAck", "Snapshot",    "Event",   "EventAck",
                                  "Ping",  "Bye",      "ObjectState", "AppData", "Pong"};
    if (type >= 1 && type <= kPacketTypes) return names[type - 1];
    return "Type " + std::to_string(type);
}

uint16_t crc16(const uint8_t* data, size_t n, uint16_t crc) {
    for (size_t i = 0; i < n; ++i) {
        crc = uint16_t(crc ^ (data[i] << 8));
        for (int b = 0; b < 8; ++b) crc = (crc & 0x8000) ? uint16_t((crc << 1) ^ 0x1021) : uint16_t(crc << 1);
    }
    return crc;
}

std::vector<uint8_t> encodeFrame(uint8_t type, const std::vector<uint8_t>& payload, uint8_t srcSlot, uint16_t seq,
                                 uint8_t flags) {
    const size_t n = std::min(payload.size(), kMaxPayload);
    std::vector<uint8_t> f;
    f.reserve(1 + kHeaderSize + n + 2);
    f.push_back(kSync);
    f.push_back(type);
    f.push_back(srcSlot);
    f.push_back(flags);
    f.push_back(0);
    put16(f, seq);
    put16(f, uint16_t(n));
    f.insert(f.end(), payload.begin(), payload.begin() + std::ptrdiff_t(n));
    put16(f, crc16(f.data() + 1, kHeaderSize + n));
    return f;
}

void FrameParser::feed(const uint8_t* data, size_t n, std::vector<Frame>& out) {
    m_buf.insert(m_buf.end(), data, data + n);
    size_t at = 0;  // consumed so far
    for (;;) {
        while (at < m_buf.size() && m_buf[at] != kSync) ++at;  // hunt for the sync byte
        if (m_buf.size() - at < 1 + kHeaderSize) break;
        const uint8_t* h = m_buf.data() + at + 1;
        const uint16_t len = get16(h + 6);
        if (len > kMaxPayload) {  // a mis-sync: hunt again from the next byte
            ++resyncs;
            ++at;
            continue;
        }
        const size_t total = 1 + kHeaderSize + len + 2;
        if (m_buf.size() - at < total) break;
        if (crc16(h, kHeaderSize + len) != get16(h + kHeaderSize + len)) {
            ++crcErrors;
            ++at;
            continue;
        }
        Frame f;
        f.type = h[0];
        f.srcSlot = h[1];
        f.flags = h[2];
        f.reserved = h[3];
        f.seq = get16(h + 4);
        f.payload.assign(h + kHeaderSize, h + kHeaderSize + len);
        out.push_back(std::move(f));
        ++frames;
        at += total;
    }
    m_buf.erase(m_buf.begin(), m_buf.begin() + std::ptrdiff_t(at));
}

// ---- protobuf ----

static void putVarint(std::vector<uint8_t>& b, uint64_t v) {
    while (v >= 0x80) {
        b.push_back(uint8_t(v | 0x80));
        v >>= 7;
    }
    b.push_back(uint8_t(v));
}

void encodeSio(const uint8_t* data, size_t n, std::vector<uint8_t>& out) {
    for (size_t at = 0; at < n; at += kMaxSioData) {
        const size_t k = std::min(kMaxSioData, n - at);
        std::vector<uint8_t> inner;  // DataTransfer{1: data}
        inner.push_back(0x0A);
        putVarint(inner, k);
        inner.insert(inner.end(), data + at, data + at + k);
        std::vector<uint8_t> msg;  // SIOPayload{1: DataTransfer}
        msg.push_back(0x0A);
        putVarint(msg, inner.size());
        msg.insert(msg.end(), inner.begin(), inner.end());
        out.push_back(uint8_t(msg.size()));  // at most 251 with k <= 245
        out.insert(out.end(), msg.begin(), msg.end());
    }
}

namespace {
// Reads protobuf fields from [p, end); false when the bytes are not well formed.
struct Reader {
    const uint8_t *p, *end;
    bool varint(uint64_t* v) {
        uint64_t r = 0;
        for (int shift = 0; shift < 64; shift += 7) {
            if (p >= end) return false;
            const uint8_t b = *p++;
            r |= uint64_t(b & 0x7F) << shift;
            if (!(b & 0x80)) {
                *v = r;
                return true;
            }
        }
        return false;
    }
    // Skips one field of `wire` type; false if it cannot.
    bool skip(unsigned wire) {
        uint64_t v;
        switch (wire) {
            case 0:
                return varint(&v);
            case 1:
                if (end - p < 8) return false;
                p += 8;
                return true;
            case 2:
                if (!varint(&v) || uint64_t(end - p) < v) return false;
                p += v;
                return true;
            case 5:
                if (end - p < 4) return false;
                p += 4;
                return true;
            default:
                return false;
        }
    }
};
}  // namespace

void SioDecoder::feed(const uint8_t* data, size_t n, std::vector<uint8_t>& out) {
    m_buf.insert(m_buf.end(), data, data + n);
    size_t at = 0;
    while (at < m_buf.size()) {
        const size_t size = m_buf[at];
        if (m_buf.size() - at < 1 + size) break;
        const uint8_t* msg = m_buf.data() + at + 1;
        at += 1 + size;
        ++messages;
        Reader r{msg, msg + size};
        std::vector<uint8_t> got;
        bool ok = true, flow = false;
        while (ok && r.p < r.end) {
            uint64_t key;
            if (!r.varint(&key)) {
                ok = false;
                break;
            }
            const unsigned field = unsigned(key >> 3), wire = unsigned(key & 7);
            if (field == 1 && wire == 2) {  // DataTransfer
                uint64_t len;
                if (!r.varint(&len) || uint64_t(r.end - r.p) < len) {
                    ok = false;
                    break;
                }
                Reader in{r.p, r.p + len};
                r.p += len;
                while (ok && in.p < in.end) {
                    uint64_t ik;
                    if (!in.varint(&ik)) {
                        ok = false;
                        break;
                    }
                    if ((ik >> 3) == 1 && (ik & 7) == 2) {
                        uint64_t dl;
                        if (!in.varint(&dl) || uint64_t(in.end - in.p) < dl) {
                            ok = false;
                            break;
                        }
                        got.insert(got.end(), in.p, in.p + dl);
                        in.p += dl;
                    } else if (!in.skip(unsigned(ik & 7)))
                        ok = false;
                }
            } else {
                if (field == 2) flow = true;
                if (!r.skip(wire)) ok = false;
            }
        }
        if (!ok) {
            ++decodeErrors;
            continue;
        }
        if (got.empty() && flow) ++flowControls;
        out.insert(out.end(), got.begin(), got.end());
    }
    m_buf.erase(m_buf.begin(), m_buf.begin() + std::ptrdiff_t(at));
}

// ---- the two wires ----

const char* wireName(Wire w) { return w == Wire::Raw ? "tcp" : "sio1"; }

void WireCodec::decode(const uint8_t* data, size_t n, std::vector<uint8_t>& psnl) {
    if (m_wire == Wire::Raw)
        psnl.insert(psnl.end(), data, data + n);
    else
        m_sio.feed(data, n, psnl);
}

void WireCodec::encode(const uint8_t* data, size_t n, std::vector<uint8_t>& out) const {
    if (m_wire == Wire::Raw)
        out.insert(out.end(), data, data + n);
    else
        encodeSio(data, n, out);
}

// ---- payloads ----

std::optional<HelloPayload> parseHello(const std::vector<uint8_t>& b) {
    if (b.size() != 16) return std::nullopt;
    HelloPayload h;
    h.magic = get32(&b[0]);
    h.protoVersion = get16(&b[4]);
    h.sceneHash = get32(&b[8]);
    h.tiebreak = get32(&b[12]);
    return h;
}

std::vector<uint8_t> packHello(const HelloPayload& h) {
    std::vector<uint8_t> b;
    put32(b, h.magic);
    put16(b, h.protoVersion);
    put16(b, 0);
    put32(b, h.sceneHash);
    put32(b, h.tiebreak);
    return b;
}

std::optional<HelloAckPayload> parseHelloAck(const std::vector<uint8_t>& b) {
    if (b.size() != 16) return std::nullopt;
    HelloAckPayload a;
    a.magic = get32(&b[0]);
    a.protoVersion = get16(&b[4]);
    a.yourSlot = b[6];
    a.hostSlot = b[7];
    a.sceneHash = get32(&b[8]);
    a.playerCount = b[12];
    return a;
}

std::vector<uint8_t> packHelloAck(const HelloAckPayload& a) {
    std::vector<uint8_t> b;
    put32(b, a.magic);
    put16(b, a.protoVersion);
    b.push_back(a.yourSlot);
    b.push_back(a.hostSlot);
    put32(b, a.sceneHash);
    b.push_back(a.playerCount);
    b.insert(b.end(), 3, 0);
    return b;
}

// ---- snapshots ----

static constexpr int64_t kFp12TwoPi = 25736;  // one turn in 4.12 fixed point

static int64_t normalYaw(int32_t yaw) { return ((int64_t(yaw) % kFp12TwoPi) + kFp12TwoPi) % kFp12TwoPi; }

std::vector<uint8_t> buildSnapshot(std::vector<std::pair<uint8_t, Avatar>> members, std::vector<WorldObject> objects) {
    std::stable_sort(members.begin(), members.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
    std::vector<uint8_t> b;
    const size_t records = members.size() + objects.size();
    if (records >= 2) {  // compact pays for itself from 2 records
        int64_t lo[3], hi[3];
        for (int k = 0; k < 3; ++k) lo[k] = hi[k] = 0;
        for (size_t i = 0; i < records; ++i) {
            const int64_t v[3] = {i < members.size() ? members[i].second.px : objects[i - members.size()].px,
                                  i < members.size() ? members[i].second.py : objects[i - members.size()].py,
                                  i < members.size() ? members[i].second.pz : objects[i - members.size()].pz};
            for (int k = 0; k < 3; ++k) {
                if (i == 0 || v[k] < lo[k]) lo[k] = v[k];
                if (i == 0 || v[k] > hi[k]) hi[k] = v[k];
            }
        }
        const int64_t spread = std::max({hi[0] - lo[0], hi[1] - lo[1], hi[2] - lo[2]});
        int shift = -1;
        for (int s = 0; s <= 15; ++s)
            if ((spread >> s) <= 0xFFFF) {
                shift = s;
                break;
            }
        if (shift >= 0) {
            // As many objects as fit one frame: 16 bytes of header and origin, 10 an avatar, 11 an object.
            const size_t room = (kMaxPayload - 16 - 10 * members.size()) / 11;
            if (objects.size() > room) objects.resize(room);
            b.push_back(uint8_t(members.size()));
            b.push_back(uint8_t(objects.size()));
            b.push_back(1);  // SNAP_FORMAT_COMPACT
            b.push_back(uint8_t(shift));
            for (int k = 0; k < 3; ++k) put32(b, uint32_t(int32_t(lo[k])));
            for (const auto& [slot, a] : members) {
                b.push_back(slot);
                b.push_back(a.flags);
                put16(b, uint16_t((int64_t(a.px) - lo[0]) >> shift));
                put16(b, uint16_t((int64_t(a.py) - lo[1]) >> shift));
                put16(b, uint16_t((int64_t(a.pz) - lo[2]) >> shift));
                put16(b, uint16_t(normalYaw(a.yaw)));
            }
            for (const WorldObject& o : objects) {
                put16(b, o.actorId);
                b.push_back(o.flags);
                put16(b, uint16_t((int64_t(o.px) - lo[0]) >> shift));
                put16(b, uint16_t((int64_t(o.py) - lo[1]) >> shift));
                put16(b, uint16_t((int64_t(o.pz) - lo[2]) >> shift));
                put16(b, uint16_t(normalYaw(o.yaw)));
            }
            return b;
        }
    }
    const size_t room = (kMaxPayload - 4) / 20 - std::min(members.size(), (kMaxPayload - 4) / 20);
    if (objects.size() > room) objects.resize(room);
    b.push_back(uint8_t(members.size()));
    b.push_back(uint8_t(objects.size()));
    b.push_back(0);  // SNAP_FORMAT_LEGACY
    b.push_back(0);
    for (const auto& [slot, a] : members) {
        b.push_back(slot);
        b.push_back(a.flags);
        put16(b, 0);
        put32(b, uint32_t(a.px));
        put32(b, uint32_t(a.py));
        put32(b, uint32_t(a.pz));
        put32(b, uint32_t(a.yaw));
    }
    for (const WorldObject& o : objects) {
        put16(b, o.actorId);
        b.push_back(o.flags);
        b.push_back(0);
        put32(b, uint32_t(o.px));
        put32(b, uint32_t(o.py));
        put32(b, uint32_t(o.pz));
        put32(b, uint32_t(o.yaw));
    }
    return b;
}

}  // namespace editor::relay
