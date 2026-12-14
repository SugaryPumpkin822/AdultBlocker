#pragma once
#include <spdlog/logger.h>
#include <filesystem>
#include <memory>

namespace pb {
/// Creates a thread-safe rotating file logger (5 MiB x 3). Throws on failure.
std::shared_ptr<spdlog::logger> make_logger(const std::filesystem::path& file, spdlog::level::level_enum level);
}
