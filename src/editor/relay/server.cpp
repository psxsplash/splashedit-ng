#include <algorithm>
#include <chrono>
#include <cstring>

#include "editor/relay.hh"
#include "editor/relay/internal.hh"

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <winsock2.h>
#include <ws2tcpip.h>
#else
#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <poll.h>
#include <sys/socket.h>
#include <unistd.h>
#endif

namespace editor::relay {

// ---- the server ----

#ifdef _WIN32
using Sock = SOCKET;
static const Sock kNoSock = INVALID_SOCKET;
static void closeSock(Sock s) { closesocket(s); }
static bool wouldBlock() { return WSAGetLastError() == WSAEWOULDBLOCK; }
static void nonBlocking(Sock s) {
    u_long on = 1;
    ioctlsocket(s, FIONBIO, &on);
}
using PollFd = WSAPOLLFD;
static int pollFds(PollFd* fds, size_t n, int ms) { return WSAPoll(fds, ULONG(n), ms); }
static int sendFlags() { return 0; }
#else
using Sock = int;
static const Sock kNoSock = -1;
static void closeSock(Sock s) { ::close(s); }
static bool wouldBlock() { return errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR; }
static void nonBlocking(Sock s) {
    fcntl(s, F_SETFL, fcntl(s, F_GETFL, 0) | O_NONBLOCK);
    fcntl(s, F_SETFD, FD_CLOEXEC);  // not into the consoles Play starts
}
using PollFd = pollfd;
static int pollFds(PollFd* fds, size_t n, int ms) { return ::poll(fds, nfds_t(n), ms); }
#ifdef MSG_NOSIGNAL
static int sendFlags() { return MSG_NOSIGNAL; }
#else
static int sendFlags() { return 0; }
#endif
#endif

struct Relay::Impl {
    mutable std::mutex mu;  // hub
    Hub hub;
    Sock listener = kNoSock, rawListener = kNoSock;
    struct Conn {
        Sock sock = kNoSock;
        int id = 0;
        WireCodec codec;
        std::vector<uint8_t> out;
        bool dead = false;
    };
    std::vector<Conn> conns;
    std::chrono::steady_clock::time_point started = std::chrono::steady_clock::now();
#ifdef _WIN32
    bool wsa = false;
#endif
    double now() const { return std::chrono::duration<double>(std::chrono::steady_clock::now() - started).count(); }
};

// A non-blocking listener on 127.0.0.1:`port` (0: the system picks), or
// kNoSock with `why` set. `reuse`: a port a closed connection of the last
// session still holds (TIME_WAIT) can be bound again, but never one another
// server listens on: SO_REUSEADDR does that on Linux only (BSD and macOS let
// it share a port someone holds on 0.0.0.0), SO_EXCLUSIVEADDRUSE on Windows.
static Sock listenOn(uint16_t port, bool reuse, uint16_t* bound, std::string* why) {
#ifdef SOCK_CLOEXEC
    Sock s = socket(AF_INET, SOCK_STREAM | SOCK_CLOEXEC, IPPROTO_TCP);
#else
    Sock s = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
#endif
    if (s == kNoSock) {
        *why = "cannot open a socket";
        return kNoSock;
    }
    if (reuse) {
        int one = 1;
#if defined(_WIN32)
        setsockopt(s, SOL_SOCKET, SO_EXCLUSIVEADDRUSE, reinterpret_cast<const char*>(&one), sizeof one);
#elif defined(__linux__)
        setsockopt(s, SOL_SOCKET, SO_REUSEADDR, &one, sizeof one);
#else
        (void)one;
#endif
    }
    sockaddr_in a;
    std::memset(&a, 0, sizeof a);
    a.sin_family = AF_INET;
    a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    a.sin_port = htons(port);
    if (bind(s, reinterpret_cast<const sockaddr*>(&a), sizeof a) != 0 || listen(s, 16) != 0) {
#ifdef _WIN32
        const bool inUse = WSAGetLastError() == WSAEADDRINUSE || WSAGetLastError() == WSAEACCES;
#else
        const bool inUse = errno == EADDRINUSE;
#endif
        *why = "cannot listen on 127.0.0.1" + (port ? ":" + std::to_string(port) : std::string()) +
               (inUse ? ": another program (a psnl_server?) holds the port" : "");
        closeSock(s);
        return kNoSock;
    }
    sockaddr_in b;
    socklen_t n = sizeof b;
    if (getsockname(s, reinterpret_cast<sockaddr*>(&b), &n) != 0) {
        *why = "has no port";
        closeSock(s);
        return kNoSock;
    }
    *bound = ntohs(b.sin_port);
    nonBlocking(s);
    return s;
}

Relay::Relay() : m(std::make_unique<Impl>()) {}

Relay::~Relay() { stop(); }

bool Relay::start(std::string* error, std::optional<uint16_t> rawPort, std::string* rawError) {
    stop();
    m = std::make_unique<Impl>();
    m_rawPort = 0;
    if (rawError) rawError->clear();
    auto fail = [&](const std::string& what) {
        if (error) *error = what;
        return false;
    };
#ifdef _WIN32
    WSADATA wsa;
    if (WSAStartup(MAKEWORD(2, 2), &wsa) != 0) return fail("Winsock did not start");
    m->wsa = true;
#endif
    std::string why;
    m->listener = listenOn(0, false, &m_port, &why);
    if (m->listener == kNoSock) return fail("the relay " + why);
    if (rawPort) {
        m->rawListener = listenOn(*rawPort, true, &m_rawPort, &why);
        if (m->rawListener == kNoSock && rawError) *rawError = "the relay's raw PSNL port " + why;
    }
    m_accepted = 0;
    m_stop = false;
    m_running = true;
    m_thread = std::thread([this] { run(); });
    return true;
}

void Relay::stop() {
    if (m_thread.joinable()) {
        m_stop = true;
        m_thread.join();
    }
    m_running = false;
    if (!m) return;
    for (Impl::Conn& c : m->conns)
        if (c.sock != kNoSock) closeSock(c.sock);
    m->conns.clear();
    if (m->listener != kNoSock) closeSock(m->listener);
    if (m->rawListener != kNoSock) closeSock(m->rawListener);
    m->listener = m->rawListener = kNoSock;
#ifdef _WIN32
    if (m->wsa) WSACleanup();
    m->wsa = false;
#endif
}

void Relay::run() {
    std::vector<PollFd> fds;
    std::vector<uint8_t> buf(4096), data;
    while (!m_stop) {
        fds.clear();
        for (Sock ls : {m->listener, m->rawListener}) {
            if (ls == kNoSock) continue;
            PollFd l{};
            l.fd = ls;
            l.events = POLLIN;
            fds.push_back(l);
        }
        const size_t base = fds.size();  // conn i is fds[base + i]
        for (const Impl::Conn& c : m->conns) {
            PollFd p{};
            p.fd = c.sock;
            p.events = short(POLLIN | (c.out.empty() ? 0 : POLLOUT));
            fds.push_back(p);
        }
        pollFds(fds.data(), fds.size(), 5);
        // New consoles, in the order they connect (Play waits for console k
        // before starting k + 1, so the order across both ports is theirs).
        for (const Wire wire : {Wire::Sio, Wire::Raw})
            for (;;) {
                const Sock ls = wire == Wire::Raw ? m->rawListener : m->listener;
                if (ls == kNoSock) break;
                    // Close-on-exec from the start: Play may be starting a console on another thread.
#if defined(SOCK_CLOEXEC) && defined(__linux__)
                Sock s = accept4(ls, nullptr, nullptr, SOCK_CLOEXEC);
#else
                Sock s = accept(ls, nullptr, nullptr);
#endif
                if (s == kNoSock) break;
                nonBlocking(s);
                int one = 1;
                setsockopt(s, IPPROTO_TCP, TCP_NODELAY, reinterpret_cast<const char*>(&one), sizeof one);
#ifdef SO_NOSIGPIPE
                setsockopt(s, SOL_SOCKET, SO_NOSIGPIPE, &one, sizeof one);
#endif
                Impl::Conn c;
                c.sock = s;
                c.codec = WireCodec(wire);
                {
                    std::lock_guard<std::mutex> lock(m->mu);
                    c.id = m->hub.connect(m->now(), wire);
                }
                m->conns.push_back(std::move(c));
                ++m_accepted;
            }
        const double now = m->now();
        for (size_t i = 0; i < m->conns.size(); ++i) {
            Impl::Conn& c = m->conns[i];
            const short re = base + i < fds.size() ? fds[base + i].revents : short(0);
            if (!(re & (POLLIN | POLLHUP | POLLERR))) continue;
            for (;;) {
                const auto got = recv(c.sock, reinterpret_cast<char*>(buf.data()), int(buf.size()), 0);
                if (got > 0) {
                    data.clear();
                    c.codec.decode(buf.data(), size_t(got), data);
                    if (!data.empty()) {
                        std::lock_guard<std::mutex> lock(m->mu);
                        m->hub.receive(c.id, data.data(), data.size(), now);
                    }
                    continue;
                }
                if (got < 0 && wouldBlock()) break;
                c.dead = true;  // closed, or failed
                break;
            }
        }
        std::vector<std::pair<int, std::vector<uint8_t>>> out;
        std::vector<int> closed;
        {
            std::lock_guard<std::mutex> lock(m->mu);
            for (const Impl::Conn& c : m->conns)
                if (c.dead) m->hub.disconnect(c.id, now);
            m->hub.tick(now);
            out = m->hub.takeOutput();
            closed = m->hub.takeClosed();
        }
        for (auto& [id, bytes] : out)
            for (Impl::Conn& c : m->conns)
                if (c.id == id && !c.dead) c.codec.encode(bytes.data(), bytes.size(), c.out);
        for (Impl::Conn& c : m->conns) {
            if (std::find(closed.begin(), closed.end(), c.id) != closed.end()) c.dead = true;
            while (!c.dead && !c.out.empty()) {
                const auto put =
                    ::send(c.sock, reinterpret_cast<const char*>(c.out.data()), int(c.out.size()), sendFlags());
                if (put > 0) {
                    c.out.erase(c.out.begin(), c.out.begin() + put);
                    continue;
                }
                if (put < 0 && wouldBlock()) break;
                c.dead = true;
            }
            // A console that stops reading must not grow this without bound.
            if (c.out.size() > (4u << 20)) c.dead = true;
        }
        for (size_t i = 0; i < m->conns.size();) {
            if (!m->conns[i].dead) {
                ++i;
                continue;
            }
            {
                std::lock_guard<std::mutex> lock(m->mu);
                m->hub.disconnect(m->conns[i].id, now);
            }
            closeSock(m->conns[i].sock);
            m->conns.erase(m->conns.begin() + std::ptrdiff_t(i));
        }
    }
}

std::vector<Connection> Relay::connections() const {
    std::lock_guard<std::mutex> lock(m->mu);
    std::vector<Connection> v;
    for (const auto& [id, c] : m->hub.connections()) v.push_back(c);
    return v;
}

std::vector<Packet> Relay::packets(uint64_t after) const {
    std::lock_guard<std::mutex> lock(m->mu);
    std::vector<Packet> v;
    for (const Packet& p : m->hub.packets())
        if (p.id > after) v.push_back(p);
    return v;
}

double Relay::seconds() const { return m->now(); }

uint64_t Relay::packetCount() const {
    std::lock_guard<std::mutex> lock(m->mu);
    return m->hub.packetCount();
}

// ---- the Network view's words ----

bool PacketFilter::shows(const Packet& p) const {
    if (p.type >= 1 && p.type <= 31 && !(types & (1u << p.type))) return false;
    if (slot < 0) return true;
    if (p.from == slot) return true;
    return std::find(p.to.begin(), p.to.end(), uint8_t(slot)) != p.to.end();
}

std::string describeType(const Packet& p) {
    if (!p.handOff()) return packetTypeName(p.type);
    std::string s = "Authority slot " + std::to_string(p.authority);
    if (p.previous != kNoSlot) s += " (was " + std::to_string(p.previous) + ")";
    return s;
}

std::string describeEnd(uint8_t slot, int conn) {
    if (slot == kRelaySlot) return "relay";
    if (slot == kNoSlot) return "conn " + std::to_string(conn);
    return "slot " + std::to_string(slot);
}

std::string describeTo(const std::vector<uint8_t>& to) {
    if (to.empty()) return "nobody";
    if (to.size() == 1 && to[0] == kRelaySlot) return "relay";
    std::string s = to.size() == 1 ? "slot " : "slots ";
    for (size_t i = 0; i < to.size(); ++i) {
        if (i) s += ", ";
        s += to[i] == kRelaySlot ? std::string("relay") : to[i] == kNoSlot ? std::string("?") : std::to_string(to[i]);
    }
    return s;
}

}  // namespace editor::relay
