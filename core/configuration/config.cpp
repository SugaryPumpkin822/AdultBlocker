#include "configuration/config.hpp"
#include <nlohmann/json.hpp>
#include <fstream>
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#endif

namespace pb {
namespace {
nlohmann::json to_json(const Config& c) {
    return {{"protection_enabled", c.protection_enabled}, {"offline_mode", c.offline_mode},
            {"ai_enabled", c.ai_enabled}, {"use_gpu", c.use_gpu}, {"ai_threshold", c.ai_threshold},
            {"cache_entries", c.cache_entries}, {"unknown_domain_action", c.unknown_domain_action},
            {"upstream_dns", c.upstream_dns}, {"ai_action", c.ai_action},
            {"log_allowed", c.log_allowed}, {"gpu_memory_mb", c.gpu_memory_mb}, {"inference_timeout_ms", c.inference_timeout_ms}};
}
}

void validate(const Config& c) {
    if (!(c.ai_threshold >= 0.5 && c.ai_threshold <= 1.0)) throw ConfigError("ai_threshold must be 0.5..1.0");
    if (c.cache_entries < 100 || c.cache_entries > 1'000'000) throw ConfigError("cache_entries must be 100..1000000");
    if (c.gpu_memory_mb < 64 || c.gpu_memory_mb > 4096) throw ConfigError("gpu_memory_mb must be 64..4096");
    if (c.inference_timeout_ms < 1 || c.inference_timeout_ms > 10000) throw ConfigError("inference_timeout_ms must be 1..10000");
    const auto& a = c.unknown_domain_action;
    if (a != "allow" && a != "review" && a != "block") throw ConfigError("unknown_domain_action must be allow, review or block");
    if (c.ai_action != "review" && c.ai_action != "block") throw ConfigError("ai_action must be review or block");
}

Config load_config(const std::filesystem::path& path) {
    if (!std::filesystem::exists(path)) return {};
    std::ifstream in(path);
    if (!in) throw ConfigError("cannot open configuration file");
    try {
        const auto input = nlohmann::json::parse(in);
        if (!input.is_object()) throw ConfigError("configuration must be a JSON object");
        auto merged = to_json(Config{});
        for (const auto& [key, value] : input.items()) {
            if (!merged.contains(key)) throw ConfigError("unknown setting: " + key);
            const auto& expected = merged.at(key);
            const bool ok = expected.is_number_float()     ? value.is_number()
                          : expected.is_number_integer()   ? value.is_number_integer()
                                                           : value.type() == expected.type();
            if (!ok) throw ConfigError("wrong type for setting: " + key);
            merged[key] = value;
        }
        // Range-check before narrowing to int.
        const auto entries = merged.at("cache_entries").get<long long>();
        if (entries < 100 || entries > 1'000'000) throw ConfigError("cache_entries must be 100..1000000");
        const auto bounded = [&](const char* key, long long low, long long high) {
            const auto v = merged.at(key).get<long long>();
            if (v < low || v > high) throw ConfigError(std::string(key) + " out of range");
            return static_cast<int>(v);
        };
        Config c{merged.at("protection_enabled"), merged.at("offline_mode"), merged.at("ai_enabled"),
                 merged.at("use_gpu"), merged.at("ai_threshold"), static_cast<int>(entries),
                 merged.at("unknown_domain_action"), merged.at("upstream_dns"), merged.at("ai_action"), merged.at("log_allowed"),
                 bounded("gpu_memory_mb", 64, 4096), bounded("inference_timeout_ms", 1, 10000)};
        validate(c);
        return c;
    } catch (const nlohmann::json::exception& e) {
        throw ConfigError(std::string("invalid configuration: ") + e.what());
    }
}

void save_config(const Config& config, const std::filesystem::path& path) {
    validate(config);
    auto temp = path;
    temp += ".tmp";
    {
        std::ofstream out(temp, std::ios::trunc);
        out << to_json(config).dump(2) << '\n';
        out.close();
        if (!out) throw ConfigError("cannot write configuration file");
    }
#ifdef _WIN32
    if (!MoveFileExW(temp.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH))
        throw ConfigError("cannot replace configuration, Windows error " + std::to_string(GetLastError()));
#else
    std::filesystem::rename(temp, path);
#endif
}
}
