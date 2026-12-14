#pragma once
#include <filesystem>
#include <stdexcept>
#include <string>

namespace pb {
struct Config {
    bool protection_enabled = true;
    bool offline_mode = false;
    bool ai_enabled = true;
    bool use_gpu = false;                          ///< CPU inference is the default.
    double ai_threshold = 0.85;                    ///< 0.5 .. 1.0
    int cache_entries = 10000;                     ///< 100 .. 1000000
    std::string unknown_domain_action = "allow";   ///< allow | review | block
    std::string upstream_dns = "1.1.1.1";          ///< IPv4 or IPv6 address of the real resolver
    std::string ai_action = "review";              ///< review (log only) | block
    bool log_allowed = false;                      ///< diagnostics: also log allowed lookups
    int gpu_memory_mb = 256;                       ///< 64 .. 4096, CUDA builds only
    int inference_timeout_ms = 50;                 ///< 1 .. 10000
    bool operator==(const Config&) const = default;
};
struct ConfigError : std::runtime_error { using std::runtime_error::runtime_error; };

/// Throws ConfigError if any value is out of range.
void validate(const Config&);
/// A missing file yields defaults. Unreadable, malformed or unknown content throws ConfigError.
Config load_config(const std::filesystem::path&);
/// Validates, writes a temporary file, then atomically replaces the target. Single writer only.
void save_config(const Config&, const std::filesystem::path&);
}
