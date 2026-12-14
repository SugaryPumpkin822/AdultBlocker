#pragma once
#include <optional>
#include <string>
#include <string_view>

namespace pb {
/// Canonical form of a UTF-8 host name: ASCII (punycode), lowercase, no trailing dot.
/// Returns nullopt for URLs, IP addresses and malformed names.
/// Non-ASCII names are converted on Windows only; other platforms reject them.
std::optional<std::string> normalize_domain(std::string_view input);
}
