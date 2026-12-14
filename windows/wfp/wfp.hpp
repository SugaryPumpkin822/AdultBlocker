#pragma once
#include <filesystem>

namespace pb::wfp {
/// Persistently blocks outbound DNS (53) and DNS-over-TLS (853) to non-loopback addresses
/// for every program except `proxy`. Needs administrator rights. Throws on failure.
void enable(const std::filesystem::path& proxy);
/// Removes those filters. Safe to call when they are absent.
void disable();
}
