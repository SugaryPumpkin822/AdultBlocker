#include "logging/log.hpp"
#include <spdlog/sinks/rotating_file_sink.h>

namespace pb {
std::shared_ptr<spdlog::logger> make_logger(const std::filesystem::path& file, spdlog::level::level_enum level) {
    if (file.has_parent_path()) std::filesystem::create_directories(file.parent_path());
    auto sink = std::make_shared<spdlog::sinks::rotating_file_sink_mt>(file.string(), 5 * 1024 * 1024, 3);
    auto logger = std::make_shared<spdlog::logger>("pornblock", std::move(sink));
    logger->set_level(level);
    logger->flush_on(spdlog::level::warn);
    return logger;
}
}
