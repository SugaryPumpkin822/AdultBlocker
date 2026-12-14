#include "dns/server.hpp"
#include <algorithm>
#include <utility>
#include <stdexcept>
#ifdef _WIN32
#include <winsock2.h>
#include <ws2tcpip.h>
#else
#include <arpa/inet.h>
#include <fcntl.h>
#include <netdb.h>
#include <sys/select.h>
#include <sys/socket.h>
#include <unistd.h>
#endif

namespace pb::dns {
namespace {
#ifdef _WIN32
using Handle = SOCKET;
constexpr Handle kBad = INVALID_SOCKET;
void startup() {
    static const int result = [] { WSADATA data; return WSAStartup(MAKEWORD(2, 2), &data); }();
    if (result != 0) throw std::runtime_error("WSAStartup failed");
}
void close_handle(Handle s) { closesocket(s); }
void set_blocking(Handle s, bool blocking) { u_long mode = blocking ? 0 : 1; ioctlsocket(s, FIONBIO, &mode); }
constexpr int kNoSignal = 0;
#else
using Handle = int;
constexpr Handle kBad = -1;
void startup() {}
void close_handle(Handle s) { close(s); }
void set_blocking(Handle s, bool blocking) {
    const int flags = fcntl(s, F_GETFL, 0);
    fcntl(s, F_SETFL, blocking ? flags & ~O_NONBLOCK : flags | O_NONBLOCK);
}
constexpr int kNoSignal = MSG_NOSIGNAL;
#endif

struct Socket {
    Handle h = kBad;
    explicit Socket(Handle handle) : h(handle) {}
    Socket(Socket&& other) noexcept : h(std::exchange(other.h, kBad)) {}
    Socket(const Socket&) = delete;
    ~Socket() { if (h != kBad) close_handle(h); }
};

struct Address { sockaddr_storage data{}; socklen_t size = 0; int family = 0; };
Address resolve(const std::string& text, std::uint16_t port) {
    startup();
    addrinfo hints{}, *found = nullptr;
    hints.ai_flags = AI_NUMERICHOST;
    if (getaddrinfo(text.c_str(), std::to_string(port).c_str(), &hints, &found) != 0 || !found)
        throw std::runtime_error("not a numeric IP address: " + text);
    Address a;
    a.family = found->ai_family;
    a.size = static_cast<socklen_t>(found->ai_addrlen);
    std::copy_n(reinterpret_cast<const char*>(found->ai_addr), found->ai_addrlen, reinterpret_cast<char*>(&a.data));
    freeaddrinfo(found);
    return a;
}
const sockaddr* raw(const Address& a) { return reinterpret_cast<const sockaddr*>(&a.data); }

bool wait(Handle s, bool writing, int milliseconds) {
    fd_set set;
    FD_ZERO(&set);
    FD_SET(s, &set);
    timeval tv{milliseconds / 1000, (milliseconds % 1000) * 1000};
    return select(static_cast<int>(s) + 1, writing ? nullptr : &set, writing ? &set : nullptr, nullptr, &tv) == 1;
}
bool send_all(Handle s, const std::uint8_t* data, std::size_t size) {
    while (size > 0) {
        if (!wait(s, true, 3000)) return false;
        const auto n = send(s, reinterpret_cast<const char*>(data), static_cast<int>(size), kNoSignal);
        if (n <= 0) return false;
        data += n;
        size -= static_cast<std::size_t>(n);
    }
    return true;
}
bool receive_all(Handle s, std::uint8_t* data, std::size_t size) {
    while (size > 0) {
        if (!wait(s, false, 3000)) return false;
        const auto n = recv(s, reinterpret_cast<char*>(data), static_cast<int>(size), 0);
        if (n <= 0) return false;
        data += n;
        size -= static_cast<std::size_t>(n);
    }
    return true;
}
bool send_framed(Handle s, const Packet& p) {
    const std::uint8_t length[2] = {static_cast<std::uint8_t>(p.size() >> 8), static_cast<std::uint8_t>(p.size())};
    return send_all(s, length, 2) && send_all(s, p.data(), p.size());
}
std::optional<Packet> receive_framed(Handle s) {
    std::uint8_t length[2];
    if (!receive_all(s, length, 2)) return std::nullopt;
    Packet p(static_cast<std::size_t>(length[0] << 8 | length[1]));
    if (!receive_all(s, p.data(), p.size())) return std::nullopt;
    return p;
}
Socket listener(const Address& a, int type) {
    Socket s(socket(a.family, type, 0));
    if (s.h == kBad) throw std::runtime_error("cannot create socket");
    const int on = 1;
#ifdef _WIN32
    // Stops another process from taking over the port.
    setsockopt(s.h, SOL_SOCKET, SO_EXCLUSIVEADDRUSE, reinterpret_cast<const char*>(&on), sizeof on);
#else
    setsockopt(s.h, SOL_SOCKET, SO_REUSEADDR, &on, sizeof on);
#endif
    if (bind(s.h, raw(a), a.size) != 0) throw std::runtime_error("cannot bind DNS port (already in use?)");
    if (type == SOCK_STREAM && listen(s.h, 16) != 0) throw std::runtime_error("cannot listen");
    set_blocking(s.h, false);
    return s;
}
}

std::optional<Packet> handle(const Packet& packet, bool tcp, FilterEngine& engine, const Forwarder& forward, spdlog::logger& log) {
    const auto question = parse_query(packet);
    if (!question) return std::nullopt;
    try {
        const auto verdict = engine.evaluate(question->name);
        const auto config = engine.config();
        // Firefox turns off its own DNS-over-HTTPS when this canary name does not exist.
        const bool canary = verdict.reason != Reason::Disabled && question->name == "use-application-dns.net";
        if (canary || verdict.decision == Decision::Block) {
            log.info("BLOCK {}", verdict.reason == Reason::InvalidDomain ? std::string("(invalid name)") : question->name);
            return make_reply(packet, *question, 3);
        }
        if (verdict.decision == Decision::Review) log.info("REVIEW {}", question->name);
        else if (config.log_allowed && verdict.decision == Decision::Allow) log.info("ALLOW {}", question->name);
        if (config.offline_mode) return make_reply(packet, *question, 2);  // nothing leaves this PC
        if (auto reply = forward(packet, tcp)) return reply;
    } catch (const std::exception& e) {
        log.error("query failed: {}", e.what());
    }
    return make_reply(packet, *question, 2);
}

Forwarder make_forwarder(const std::string& address, std::uint16_t port) {
    const auto upstream = resolve(address, port);
    return [upstream](const Packet& query, bool tcp) -> std::optional<Packet> {
        Socket s(socket(upstream.family, tcp ? SOCK_STREAM : SOCK_DGRAM, 0));
        if (s.h == kBad) return std::nullopt;
        set_blocking(s.h, false);
        const bool connected = connect(s.h, raw(upstream), upstream.size) == 0;
        if (!connected && !(tcp && wait(s.h, true, 3000))) return std::nullopt;
        set_blocking(s.h, true);
        std::optional<Packet> reply;
        if (tcp) {
            if (send_framed(s.h, query)) reply = receive_framed(s.h);
        } else if (send_all(s.h, query.data(), query.size()) && wait(s.h, false, 3000)) {
            Packet buffer(65535);
            const auto n = recv(s.h, reinterpret_cast<char*>(buffer.data()), static_cast<int>(buffer.size()), 0);
            if (n > 0) { buffer.resize(static_cast<std::size_t>(n)); reply = std::move(buffer); }
        }
        // The reply must answer this query.
        if (!reply || reply->size() < 12 || (*reply)[0] != query[0] || (*reply)[1] != query[1] || !((*reply)[2] & 0x80))
            return std::nullopt;
        return reply;
    };
}

struct Server::Sockets { Socket udp; Socket tcp; };

Server::Server(const std::string& address, std::uint16_t port, FilterEngine& engine, Forwarder forward, std::shared_ptr<spdlog::logger> log)
    : engine_(engine), forward_(std::move(forward)), log_(std::move(log)) {
    auto udp = listener(resolve(address, port), SOCK_DGRAM);
    Address bound = resolve(address, port);
    socklen_t size = bound.size;
    if (getsockname(udp.h, reinterpret_cast<sockaddr*>(&bound.data), &size) != 0) throw std::runtime_error("getsockname failed");
    char service[16];
    if (getnameinfo(raw(bound), size, nullptr, 0, service, sizeof service, NI_NUMERICSERV) != 0) throw std::runtime_error("getnameinfo failed");
    port_ = static_cast<std::uint16_t>(std::stoi(service));
    sockets_ = std::make_unique<Sockets>(Sockets{std::move(udp), listener(resolve(address, port_), SOCK_STREAM)});
    for (int i = 0; i < 8; ++i) threads_.emplace_back([this](std::stop_token stop) { serve_udp(stop); });
    for (int i = 0; i < 2; ++i) threads_.emplace_back([this](std::stop_token stop) { serve_tcp(stop); });
}

Server::~Server() { threads_.clear(); }  // jthread requests stop and joins

void Server::serve_udp(std::stop_token stop) {
    Packet buffer(4096);
    while (!stop.stop_requested()) {
        if (!wait(sockets_->udp.h, false, 500)) continue;
        sockaddr_storage client{};
        socklen_t size = sizeof client;
        const auto n = recvfrom(sockets_->udp.h, reinterpret_cast<char*>(buffer.data()), static_cast<int>(buffer.size()), 0,
                                reinterpret_cast<sockaddr*>(&client), &size);
        if (n <= 0) continue;  // another worker took it, or a transient ICMP error
        const Packet query(buffer.begin(), buffer.begin() + n);
        if (const auto reply = handle(query, false, engine_, forward_, *log_))
            if (sendto(sockets_->udp.h, reinterpret_cast<const char*>(reply->data()), static_cast<int>(reply->size()), 0,
                       reinterpret_cast<const sockaddr*>(&client), size) < 0)
                log_->warn("could not send DNS reply");
    }
}

void Server::serve_tcp(std::stop_token stop) {
    while (!stop.stop_requested()) {
        if (!wait(sockets_->tcp.h, false, 500)) continue;
        const Socket client(accept(sockets_->tcp.h, nullptr, nullptr));
        if (client.h == kBad) continue;
        set_blocking(client.h, true);
        if (const auto query = receive_framed(client.h))
            if (const auto reply = handle(*query, true, engine_, forward_, *log_))
                if (!send_framed(client.h, *reply)) log_->warn("could not send DNS reply");
    }
}
}
