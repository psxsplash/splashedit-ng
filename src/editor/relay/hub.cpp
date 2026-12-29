#include <algorithm>
#include <chrono>
#include <cstring>

#include "editor/relay.hh"
#include "editor/relay/internal.hh"

namespace editor::relay {

// ---- Hub ----

int Hub::connect(double now, Wire wire) {
    const int id = m_nextConn++;
    Session& s = m_sessions[id];
    s.id = id;
    Connection& c = m_conns[id];
    c.index = id;
    c.wire = wire;
    c.connectedAt = c.lastSeen = now;
    return id;
}

Hub::Room* Hub::room(int id) {
    for (Room& r : m_rooms)
        if (r.id == id) return &r;
    return nullptr;
}

int Hub::visiblePlayers(int conn) const {
    auto it = m_conns.find(conn);
    if (it == m_conns.end() || !it->second.room) return 1;
    for (const Room& r : m_rooms) {
        if (r.id != it->second.room) continue;
        int n = 0;
        for (const auto& [slot, member] : r.members)
            if (m_conns.at(member).sceneHash == it->second.sceneHash) ++n;
        return n;
    }
    return 1;
}

void Hub::log(double now, uint8_t from, int conn, uint8_t type, uint16_t seq, size_t size, std::vector<uint8_t> to) {
    const bool folds = type == Snapshot || type == Ping || type == Pong;
    const std::pair<int, uint8_t> key(from == kRelaySlot ? -conn : conn, type);
    if (folds) {
        auto it = m_folding.find(key);
        if (it != m_folding.end() && !m_log.empty() && it->second >= m_log.front().id) {
            Packet& p = m_log[size_t(it->second - m_log.front().id)];
            if (now - p.time < 1.0 && p.to == to && p.from == from) {
                ++p.count;
                p.size += uint32_t(size);
                return;
            }
        }
    }
    Packet p;
    p.id = m_nextPacket++;
    p.time = now;
    p.from = from;
    p.conn = conn;
    p.type = type;
    p.seq = seq;
    p.size = uint32_t(size);
    p.to = std::move(to);
    if (folds) m_folding[key] = p.id;
    m_log.push_back(std::move(p));
    while (m_log.size() > kPacketLog) m_log.pop_front();
}

void Hub::sendRaw(Session& s, const std::vector<uint8_t>& frame) {
    s.out.insert(s.out.end(), frame.begin(), frame.end());
    Connection& c = info(s);
    ++c.framesOut;
    c.bytesOut += frame.size();
}

void Hub::send(Session& s, uint8_t type, const std::vector<uint8_t>& payload, std::optional<uint16_t> seq) {
    uint16_t q;
    if (seq)
        q = *seq;
    else {
        q = s.txSeq;
        s.txSeq = uint16_t(s.txSeq + 1);
    }
    sendRaw(s, encodeFrame(type, payload, kRelaySlot, q));
}

void Hub::sendAck(Session& s, double now) {
    Connection& c = info(s);
    HelloAckPayload a;
    a.yourSlot = c.slot;
    a.hostSlot = c.authority;  // the room's authority is psxsplash's host
    a.sceneHash = c.sceneHash;
    a.playerCount = uint8_t(visiblePlayers(s.id));
    const uint16_t seq = s.txSeq;
    send(s, HelloAck, packHelloAck(a), std::nullopt);
    log(now, kRelaySlot, s.id, HelloAck, seq, 1 + kHeaderSize + 16 + 2, {c.slot});
}

void Hub::announce(int roomId, int except, double now) {
    if (quietRoomChanges) return;
    Room* r = room(roomId);
    if (!r) return;
    const std::map<uint8_t, int> members = r->members;
    for (const auto& [slot, conn] : members) {
        if (conn == except) continue;
        auto it = m_sessions.find(conn);
        if (it != m_sessions.end() && it->second.connected) sendAck(it->second, now);
    }
}

void Hub::setAuthority(Room& r, uint8_t slot, double now) {
    Packet p;
    p.id = m_nextPacket++;
    p.time = now;
    p.from = kRelaySlot;
    p.conn = r.id;
    p.type = 0;
    p.previous = r.authority;
    p.authority = slot;
    r.authority = slot;
    for (const auto& [member, conn] : r.members) {
        m_conns.at(conn).authority = slot;
        p.to.push_back(member);
    }
    m_log.push_back(std::move(p));
    while (m_log.size() > kPacketLog) m_log.pop_front();
}

bool Hub::join(Session& s, uint32_t sceneHash, double now) {
    Room* target = nullptr;
    for (Room& r : m_rooms) {
        if (r.members.size() >= size_t(kMaxSlots - kFirstPlayerSlot)) continue;
        if (r.sceneHash && *r.sceneHash != sceneHash) continue;
        target = &r;
        break;
    }
    if (!target) {
        m_rooms.push_back(Room{});
        target = &m_rooms.back();
        target->id = m_nextRoom++;
    }
    if (!target->sceneHash) target->sceneHash = sceneHash;
    uint8_t slot = kFirstPlayerSlot;
    while (slot < kMaxSlots && target->members.count(slot)) ++slot;
    if (slot >= kMaxSlots) return false;
    target->members[slot] = s.id;
    Connection& c = info(s);
    c.slot = slot;
    c.room = target->id;
    c.joined = true;
    c.authority = target->authority;
    // The first member is the authority, and stays it while it is in: a later
    // console with a lower slot (one freed by a leaver) does not take it.
    if (target->authority == kNoSlot) setAuthority(*target, slot, now);
    return true;
}

void Hub::leave(Session& s, double now) {
    Connection& c = info(s);
    Room* r = room(c.room);
    const int roomId = c.room;
    c.room = 0;
    c.joined = false;
    c.authority = kNoSlot;
    s.objects.clear();
    if (!r) return;
    r->members.erase(c.slot);
    if (r->members.empty()) {
        m_rooms.erase(std::remove_if(m_rooms.begin(), m_rooms.end(), [&](const Room& x) { return x.id == roomId; }),
                      m_rooms.end());
        return;
    }
    // The last straggler left a scene move: the room follows the rest (rooms.py Room.remove).
    std::optional<uint32_t> only;
    bool one = true;
    for (const auto& [slot, conn] : r->members) {
        const uint32_t h = m_conns.at(conn).sceneHash;
        if (only && *only != h) one = false;
        only = h;
    }
    if (one && only) r->sceneHash = only;
    // The authority left: the lowest slot still in takes over, and the acks below say so.
    if (r->authority == c.slot) setAuthority(*r, r->members.begin()->first, now);
    announce(roomId, s.id, now);
}

void Hub::close(Session& s, double now, bool told) {
    Connection& c = info(s);
    if (c.room) leave(s, now);
    s.connected = false;
    c.open = false;
    if (!told) m_closed.push_back(s.id);
    m_sessions.erase(s.id);
}

void Hub::disconnect(int conn, double now) {
    auto it = m_sessions.find(conn);
    if (it != m_sessions.end()) close(it->second, now, true);
}

void Hub::receive(int conn, const uint8_t* data, size_t n, double now) {
    auto it = m_sessions.find(conn);
    if (it == m_sessions.end()) return;
    Connection& c = info(it->second);
    c.lastSeen = now;
    c.bytesIn += n;
    std::vector<Frame> frames;
    it->second.parser.feed(data, n, frames);
    for (const Frame& f : frames) {
        auto again = m_sessions.find(conn);  // a Bye ends the session
        if (again == m_sessions.end()) break;
        ++info(again->second).framesIn;
        dispatch(again->second, f, now);
    }
}

void Hub::onHello(Session& s, const Frame& f, double now) {
    Connection& c = info(s);
    const size_t size = 1 + kHeaderSize + f.payload.size() + 2;
    const std::optional<HelloPayload> h = parseHello(f.payload);
    log(now, c.slot, s.id, Hello, f.seq, size, {kRelaySlot});
    if (!h || h->magic != kMagic || h->protoVersion != kProtoVersion)
        return;  // the console latches the mismatch itself
    if (s.connected) {
        // Again: a scene change (or a lost ack). Keep the slot, re-ack.
        const bool moved = c.sceneHash != h->sceneHash;
        c.sceneHash = h->sceneHash;
        if (moved) s.objects.clear();
        s.rxSeq.reset();
        if (Room* r = room(c.room)) {
            bool all = true;
            for (const auto& [slot, conn] : r->members)
                if (m_conns.at(conn).sceneHash != h->sceneHash) all = false;
            if (all) r->sceneHash = h->sceneHash;
        }
        sendAck(s, now);
        if (moved && c.room) announce(c.room, s.id, now);
        return;
    }
    c.sceneHash = h->sceneHash;
    if (!c.room && !join(s, h->sceneHash, now)) return;
    s.connected = true;
    sendAck(s, now);
    announce(info(s).room, s.id, now);
}

void Hub::onReliable(Session& s, const Frame& f, double now) {
    Connection& c = info(s);
    const size_t size = 1 + kHeaderSize + f.payload.size() + 2;
    std::vector<int> others;
    std::vector<uint8_t> slots;
    if (Room* r = room(c.room))
        for (const auto& [slot, conn] : r->members)
            if (conn != s.id && m_sessions.count(conn)) {
                others.push_back(conn);
                slots.push_back(slot);
            }
    const bool dup = s.rxSeq && *s.rxSeq == f.seq;
    const bool relays =
        !dup && (f.type == ObjectState || f.type == AppData || (f.type == Event && f.payload.size() >= 8));
    log(now, c.slot, s.id, f.type, f.seq, size, relays && !slots.empty() ? slots : std::vector<uint8_t>{kRelaySlot});
    // Ack duplicates too: that is what stops the sender retransmitting.
    send(s, EventAck, {}, f.seq);
    log(now, kRelaySlot, s.id, EventAck, f.seq, 1 + kHeaderSize + 2, {c.slot});
    if (dup) return;
    s.rxSeq = f.seq;
    if (!relays) return;
    // Events go on as their 8 bytes (id, arg), as psnl does; the rest as they came.
    const std::vector<uint8_t> payload =
        f.type == Event ? std::vector<uint8_t>(f.payload.begin(), f.payload.begin() + 8) : f.payload;
    for (int conn : others) send(m_sessions.at(conn), f.type, payload, std::nullopt);
}

void Hub::dispatch(Session& s, const Frame& f, double now) {
    Connection& c = info(s);
    const size_t size = 1 + kHeaderSize + f.payload.size() + 2;
    switch (f.type) {
        case Hello:
            onHello(s, f, now);
            break;
        case Snapshot: {
            log(now, c.slot, s.id, Snapshot, f.seq, size, {kRelaySlot});
            // psxsplash sends legacy records: its own avatar, then, from the
            // host, its world objects. The sender's own avatar record is kept,
            // and the world objects only from the room's authority; anything
            // else in it is ignored.
            if (!c.room || f.payload.size() < 4) break;
            const size_t count = f.payload[0], objectCount = f.payload[1];
            size_t off = 4;
            for (size_t i = 0; i < count && off + 20 <= f.payload.size(); ++i, off += 20) {
                const uint8_t* r = f.payload.data() + off;
                if (r[0] != c.slot) continue;
                s.avatar.flags = r[1];
                s.avatar.px = int32_t(get32(r + 4));
                s.avatar.py = int32_t(get32(r + 8));
                s.avatar.pz = int32_t(get32(r + 12));
                s.avatar.yaw = int32_t(get32(r + 16));
            }
            if (!c.isAuthority() || f.payload[2] != 0) break;  // legacy only: the format psxsplash sends
            s.objects.clear();
            for (size_t i = 0; i < objectCount && off + 20 <= f.payload.size(); ++i, off += 20) {
                const uint8_t* r = f.payload.data() + off;
                WorldObject o;
                o.actorId = get16(r);
                o.flags = r[2];
                o.px = int32_t(get32(r + 4));
                o.py = int32_t(get32(r + 8));
                o.pz = int32_t(get32(r + 12));
                o.yaw = int32_t(get32(r + 16));
                s.objects.push_back(o);
            }
            break;
        }
        case Event:
        case ObjectState:
        case AppData:
            onReliable(s, f, now);
            break;
        case Ping: {
            log(now, c.slot, s.id, Ping, f.seq, size, {kRelaySlot});
            if (f.payload.size() != 12) break;
            std::vector<uint8_t> pong(f.payload.begin(), f.payload.begin() + 4);  // the echo, as sent
            pong.insert(pong.end(), 8, 0);
            const uint16_t seq = s.txSeq;
            send(s, Pong, pong, std::nullopt);
            log(now, kRelaySlot, s.id, Pong, seq, 1 + kHeaderSize + 12 + 2, {c.slot});
            break;
        }
        case Bye:
            log(now, c.slot, s.id, Bye, f.seq, size, {kRelaySlot});
            close(s, now, false);
            break;
        default:
            log(now, c.slot, s.id, f.type, f.seq, size, {kRelaySlot});
            break;
    }
}

void Hub::tick(double now) {
    std::vector<int> stale;
    for (auto& [id, s] : m_sessions)
        if (now - m_conns.at(id).lastSeen > kPeerTimeoutSeconds) stale.push_back(id);
    for (int id : stale)
        if (auto it = m_sessions.find(id); it != m_sessions.end()) close(it->second, now, false);
    if (now < m_nextSnapshot) return;
    m_nextSnapshot += kSnapshotSeconds;
    if (m_nextSnapshot < now) m_nextSnapshot = now + kSnapshotSeconds;  // overran: resync, no catch-up
    for (const Room& r : m_rooms) {
        std::map<uint32_t, std::vector<std::pair<uint8_t, int>>> groups;  // scene hash -> (slot, conn)
        for (const auto& [slot, conn] : r.members) groups[m_conns.at(conn).sceneHash].push_back({slot, conn});
        for (const auto& [hash, members] : groups) {
            std::vector<std::pair<uint8_t, Avatar>> avatars;
            std::vector<uint8_t> to;
            const std::vector<WorldObject>* objects = nullptr;  // the authority's, when it is in this scene group
            for (const auto& [slot, conn] : members) {
                avatars.push_back({slot, m_sessions.at(conn).avatar});
                to.push_back(slot);
                if (slot == r.authority && !m_sessions.at(conn).objects.empty()) objects = &m_sessions.at(conn).objects;
            }
            const std::vector<uint8_t> frame = encodeFrame(Snapshot, buildSnapshot(avatars), kRelaySlot, 0);
            // The others get the authority's world objects too; the authority has them.
            const std::vector<uint8_t> withObjects =
                objects ? encodeFrame(Snapshot, buildSnapshot(avatars, *objects), kRelaySlot, 0) : frame;
            size_t bytes = 0;
            for (const auto& [slot, conn] : members) {
                const std::vector<uint8_t>& f = slot == r.authority ? frame : withObjects;
                sendRaw(m_sessions.at(conn), f);
                bytes += f.size();
            }
            log(now, kRelaySlot, r.id, Snapshot, 0, bytes, to);
        }
    }
}

std::vector<std::pair<int, std::vector<uint8_t>>> Hub::takeOutput() {
    std::vector<std::pair<int, std::vector<uint8_t>>> out;
    for (auto& [id, s] : m_sessions)
        if (!s.out.empty()) {
            out.push_back({id, std::move(s.out)});
            s.out.clear();
        }
    return out;
}

std::vector<int> Hub::takeClosed() {
    std::vector<int> c;
    c.swap(m_closed);
    return c;
}

}  // namespace editor::relay
