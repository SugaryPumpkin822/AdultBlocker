#pragma once
#include "dns/message.hpp"
#include "filtering/filter.hpp"
#include <spdlog/logger.h>
#include <functional>
#include <memory>
#include <stop_token>
#include <thread>

namespace pb::dns {
using Forwarder = std::function<std::optional<Packet>(const Packet&, bool tcp)>;
/// Applies policy to one query. Returns nullopt for packets that must be dropped.
std::optional<Packet> handle(const Packet&, bool tcp, FilterEngine&, const Forwarder&, spdlog::logger&);
/// Forwards to a real resolver (numeric address) with a 3 s timeout. Throws if the address is invalid.
Forwarder make_forwarder(const std::string& address, std::uint16_t port = 53);

/// UDP and TCP DNS listener on one numeric address. Throws if it cannot bind. Stops on destruction.
class Server {
public:
    Server(const std::string& address, std::uint16_t port, FilterEngine&, Forwarder, std::shared_ptr<spdlog::logger>);
    ~Server();
    Server(const Server&) = delete;
    Server& operator=(const Server&) = delete;
    std::uint16_t port() const { return port_; }

private:
    struct Sockets;
    void serve_udp(std::stop_token);
    void serve_tcp(std::stop_token);
    std::unique_ptr<Sockets> sockets_;
    FilterEngine& engine_;
    Forwarder forward_;
    std::shared_ptr<spdlog::logger> log_;
    std::uint16_t port_ = 0;
    std::vector<std::jthread> threads_;
};
}
