#include "test_helpers.hh"

using namespace edtest;

namespace {

// One room, two wires: a console on redux's SIO1 client and one on PCDRV
// tcp:// join the same scene, see each other in their HelloAcks and get each
// other's Events, each in its own wire's bytes.
void testRelayMixedRoom() {
    rl::Hub h;
    rl::WireCodec sio(rl::Wire::Sio), raw(rl::Wire::Raw);
    const int cs = h.connect(0, rl::Wire::Sio), cr = h.connect(0, rl::Wire::Raw);
    std::vector<uint8_t> sioHello;
    const std::vector<uint8_t> hello = helloFrame(0xAB);
    for (uint8_t b : hello) rl::encodeSio(&b, 1, sioHello);  // as redux: a byte a message
    wireIn(h, cs, sio, sioHello, 3, 0.1);
    wireIn(h, cr, raw, helloFrame(0xAB), 4, 0.2);
    // What each console reads, through its own wire.
    auto readSio = [&](const std::vector<uint8_t>& bytes) {
        rl::SioDecoder d;
        std::vector<uint8_t> psnl;
        d.feed(bytes.data(), bytes.size(), psnl);
        CHECK(d.decodeErrors == 0 && (bytes.empty() || d.messages > 0));
        rl::FrameParser p;
        std::vector<rl::Frame> f;
        p.feed(psnl.data(), psnl.size(), f);
        return f;
    };
    auto readRaw = [&](const std::vector<uint8_t>& bytes) {
        rl::FrameParser p;
        std::vector<rl::Frame> f;
        p.feed(bytes.data(), bytes.size(), f);
        // Frames and nothing else: no protobuf around them.
        size_t framed = 0;
        for (const rl::Frame& one : f) framed += 1 + rl::kHeaderSize + one.payload.size() + 2;
        CHECK(p.crcErrors == 0 && p.resyncs == 0 && framed == bytes.size());
        return f;
    };
    auto out = h.takeOutput();
    std::vector<uint8_t> toSio, toRaw;
    for (auto& [c, bytes] : out) (c == cs ? sio : raw).encode(bytes.data(), bytes.size(), c == cs ? toSio : toRaw);
    const std::vector<rl::HelloAckPayload> sa = acksIn(readSio(toSio)), ra = acksIn(readRaw(toRaw));
    // The SIO1 console: its own ack, then told of the raw one (2 players); the raw one joins as 2 of 2.
    CHECK(sa.size() == 2 && sa[0].yourSlot == 1 && sa[1].playerCount == 2 && sa[1].hostSlot == 1);
    CHECK(ra.size() == 1 && ra[0].yourSlot == 2 && ra[0].playerCount == 2 && ra[0].hostSlot == 1);
    CHECK(h.visiblePlayers(cs) == 2 && h.visiblePlayers(cr) == 2);
    // An Event from the raw console reaches the SIO1 one, and back.
    const std::vector<uint8_t> ev = {7, 0, 0, 0, 0xE9, 3, 0, 0};
    wireIn(h, cr, raw, rl::encodeFrame(rl::Event, ev, 2, 5), 3, 1.0);
    out = h.takeOutput();
    toSio.clear();
    toRaw.clear();
    for (auto& [c, bytes] : out) (c == cs ? sio : raw).encode(bytes.data(), bytes.size(), c == cs ? toSio : toRaw);
    std::vector<rl::Frame> fs = readSio(toSio), fr = readRaw(toRaw);
    CHECK(fs.size() == 1 && fs[0].type == rl::Event && fs[0].payload == ev);
    CHECK(fr.size() == 1 && fr[0].type == rl::EventAck && fr[0].seq == 5);
    std::vector<uint8_t> sioEv;
    const std::vector<uint8_t> ev2 = rl::encodeFrame(rl::Event, {8, 0, 0, 0, 1, 0, 0, 0}, 1, 3);
    rl::encodeSio(ev2.data(), ev2.size(), sioEv);
    wireIn(h, cs, sio, sioEv, sioEv.size(), 1.1);
    out = h.takeOutput();
    toRaw.clear();
    for (auto& [c, bytes] : out)
        if (c == cr) raw.encode(bytes.data(), bytes.size(), toRaw);
    fr = readRaw(toRaw);
    CHECK(fr.size() == 1 && fr[0].type == rl::Event && fr[0].payload[0] == 8);
    // The snapshot: both avatars to both, each on its own wire.
    h.tick(2.0);
    out = h.takeOutput();
    toSio.clear();
    toRaw.clear();
    for (auto& [c, bytes] : out) (c == cs ? sio : raw).encode(bytes.data(), bytes.size(), c == cs ? toSio : toRaw);
    fs = readSio(toSio);
    fr = readRaw(toRaw);
    CHECK(fs.size() == 1 && fs[0].type == rl::Snapshot && fr.size() == 1 && fr[0].type == rl::Snapshot &&
          fs[0].payload == fr[0].payload && !fs[0].payload.empty() && fs[0].payload[0] == 2);  // 2 avatars
}

// The server on a socket: three clients speaking redux's wire get slots 1, 2
// and 3 in the order they connected.
void testRelaySocket() {
#ifndef _WIN32
    rl::Relay relay;
    std::string err;
    CHECK(relay.start(&err) && relay.port() != 0 && relay.running());
    int socks[3] = {-1, -1, -1};
    for (int i = 0; i < 3; ++i) {
        socks[i] = socket(AF_INET, SOCK_STREAM, 0);
        sockaddr_in a{};
        a.sin_family = AF_INET;
        a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
        a.sin_port = htons(relay.port());
        CHECK(connect(socks[i], reinterpret_cast<sockaddr*>(&a), sizeof a) == 0);
        // Accepted in order before the next connects, as Play waits for console k.
        const auto until = std::chrono::steady_clock::now() + std::chrono::seconds(5);
        while (relay.accepted() < i + 1 && std::chrono::steady_clock::now() < until)
            std::this_thread::sleep_for(std::chrono::milliseconds(2));
        CHECK(relay.accepted() == i + 1);
        // As redux: a FlowControl, then one DataTransfer per byte.
        std::vector<uint8_t> wire = {6, 0x12, 4, 0x08, 1, 0x10, 1};
        for (uint8_t b : helloFrame(0xC0FFEE)) wire.insert(wire.end(), {5, 0x0A, 3, 0x0A, 1, b});
        CHECK(send(socks[i], wire.data(), wire.size(), 0) == ssize_t(wire.size()));
    }
    for (int i = 0; i < 3; ++i) {
        rl::SioDecoder d;
        rl::FrameParser p;
        std::vector<rl::Frame> frames;
        std::optional<rl::HelloAckPayload> ack;
        const auto until = std::chrono::steady_clock::now() + std::chrono::seconds(5);
        while (!ack && std::chrono::steady_clock::now() < until) {
            pollfd pf{socks[i], POLLIN, 0};
            if (poll(&pf, 1, 50) <= 0) continue;
            uint8_t buf[2048];
            const ssize_t n = recv(socks[i], buf, sizeof buf, 0);
            if (n <= 0) break;
            std::vector<uint8_t> data;
            d.feed(buf, size_t(n), data);
            p.feed(data.data(), data.size(), frames);
            if (std::vector<rl::HelloAckPayload> acks = acksIn(frames); !acks.empty()) ack = acks.front();
        }
        CHECK(ack && ack->yourSlot == i + 1 && d.decodeErrors == 0);
    }
    const std::vector<rl::Connection> conns = relay.connections();
    CHECK(conns.size() == 3);
    for (size_t i = 0; i < conns.size(); ++i)
        CHECK(conns[i].index == int(i + 1) && conns[i].slot == i + 1 && conns[i].joined);
    CHECK(relay.packetCount() >= 6);
    for (int s : socks) close(s);
    relay.stop();
    CHECK(!relay.running() && relay.packets().size() >= 6);  // kept for the Network view
    CHECK(relay.rawPort() == 0);                             // not asked for

    // The raw port too: a SIO1 client and a raw PSNL stream share one room.
    // One another server holds is reported, and the relay runs without it.
    std::string rawErr;
    CHECK(relay.start(&err, uint16_t(0), &rawErr) && relay.rawPort() != 0 && relay.rawPort() != relay.port() &&
          rawErr.empty());
    auto dial = [](uint16_t port) {
        const int s = socket(AF_INET, SOCK_STREAM, 0);
        sockaddr_in a{};
        a.sin_family = AF_INET;
        a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
        a.sin_port = htons(port);
        CHECK(connect(s, reinterpret_cast<sockaddr*>(&a), sizeof a) == 0);
        return s;
    };
    const int ss = dial(relay.port());
    std::vector<uint8_t> wire;
    for (uint8_t b : helloFrame(0xBEEF)) rl::encodeSio(&b, 1, wire);
    CHECK(send(ss, wire.data(), wire.size(), 0) == ssize_t(wire.size()));
    const int rs = dial(relay.rawPort());
    const std::vector<uint8_t> hello = helloFrame(0xBEEF);
    CHECK(send(rs, hello.data(), 5, 0) == 5 &&
          send(rs, hello.data() + 5, hello.size() - 5, 0) == ssize_t(hello.size() - 5));
    std::optional<rl::HelloAckPayload> rawAck;
    {
        rl::FrameParser p;
        std::vector<rl::Frame> frames;
        const auto until = std::chrono::steady_clock::now() + std::chrono::seconds(5);
        while (!rawAck && std::chrono::steady_clock::now() < until) {
            pollfd pf{rs, POLLIN, 0};
            if (poll(&pf, 1, 50) <= 0) continue;
            uint8_t buf[2048];
            const ssize_t n = recv(rs, buf, sizeof buf, 0);
            if (n <= 0) break;
            p.feed(buf, size_t(n), frames);
            if (std::vector<rl::HelloAckPayload> acks = acksIn(frames); !acks.empty()) rawAck = acks.front();
        }
    }
    CHECK(rawAck && rawAck->yourSlot == 2 && rawAck->playerCount == 2);
    const std::vector<rl::Connection> mixed = relay.connections();
    CHECK(mixed.size() == 2 && mixed[0].wire == rl::Wire::Sio && mixed[1].wire == rl::Wire::Raw && mixed[1].joined);
    const uint16_t held = relay.rawPort();
    rl::Relay second;  // a second relay (or a psnl_server) cannot have it
    CHECK(second.start(&err, held, &rawErr) && second.running() && second.rawPort() == 0 &&
          rawErr.find(std::to_string(held)) != std::string::npos && rawErr.find("holds the port") != std::string::npos);
    second.stop();
    close(ss);
    close(rs);
    relay.stop();
#endif
}

}  // namespace

TEST(Relay, testRelayMixedRoom) { testRelayMixedRoom(); }
TEST(Relay, testRelaySocket) { testRelaySocket(); }
