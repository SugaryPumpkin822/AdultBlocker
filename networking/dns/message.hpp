#pragma once
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace pb::dns {
using Packet = std::vector<std::uint8_t>;
struct Question { std::string name; std::uint16_t type; std::size_t end; /**< offset after the question */ };
/// Parses a standard one-question query. Anything else yields nullopt.
std::optional<Question> parse_query(std::span<const std::uint8_t>);
/// Builds an answerless reply (rcode 2 = SERVFAIL, 3 = NXDOMAIN) echoing the question.
Packet make_reply(std::span<const std::uint8_t> query, const Question&, std::uint8_t rcode);
}
