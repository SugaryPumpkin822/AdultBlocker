#pragma once
#include <spdlog/logger.h>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <thread>

namespace pb::ipc {
/// Sends one message to the service. nullopt if it is unreachable.
std::optional<std::string> request(const std::string& message);

/// Local-only named pipe answering one request per connection. Throws if the name is already taken.
class PipeServer {
public:
    using Handler = std::function<std::string(const std::string&)>;
    PipeServer(Handler, std::shared_ptr<spdlog::logger>);
    ~PipeServer();

private:
    void* pipe_;
    std::jthread thread_;
};
}
