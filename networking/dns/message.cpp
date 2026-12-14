#include "dns/message.hpp"

namespace pb::dns {
std::optional<Question> parse_query(std::span<const std::uint8_t> p) {
    if (p.size() < 17 || (p[2] & 0xF8) != 0 || p[4] != 0 || p[5] != 1) return std::nullopt;  // QR=0, opcode=0, QDCOUNT=1
    Question q{};
    std::size_t at = 12;
    while (at < p.size() && p[at] != 0) {
        const std::size_t length = p[at++];
        if (length > 63 || at + length > p.size() || q.name.size() + length > 253) return std::nullopt;
        if (!q.name.empty()) q.name += '.';
        for (std::size_t i = 0; i < length; ++i) {
            if (p[at + i] == '.') return std::nullopt;
            q.name += static_cast<char>(p[at + i]);
        }
        at += length;
    }
    if (at + 5 > p.size()) return std::nullopt;
    q.type = static_cast<std::uint16_t>(p[at + 1] << 8 | p[at + 2]);
    q.end = at + 5;
    return q;
}

Packet make_reply(std::span<const std::uint8_t> query, const Question& q, std::uint8_t rcode) {
    Packet r(query.begin(), query.begin() + static_cast<std::ptrdiff_t>(q.end));
    r[2] = static_cast<std::uint8_t>(0x80 | (query[2] & 0x01));  // response, keep RD
    r[3] = static_cast<std::uint8_t>(0x80 | (rcode & 0x0F));     // recursion available
    for (std::size_t i = 6; i < 12; ++i) r[i] = 0;
    return r;
}
}
