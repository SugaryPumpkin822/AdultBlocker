#include "filtering/domain.hpp"
#include <algorithm>
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#endif

namespace pb {
namespace {
std::optional<std::string> to_ascii(std::string_view in) {
    if (std::ranges::all_of(in, [](unsigned char c) { return c < 0x80; })) return std::string(in);
#ifdef _WIN32
    wchar_t wide[512];
    const int n = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, in.data(), static_cast<int>(in.size()), wide, 512);
    if (n <= 0) return std::nullopt;
    wchar_t ascii[256];
    const int m = IdnToAscii(0, wide, n, ascii, 256);
    if (m <= 0) return std::nullopt;
    std::string out;
    for (int i = 0; i < m; ++i) out += static_cast<char>(ascii[i]);
    return out;
#else
    return std::nullopt;
#endif
}
}

std::optional<std::string> normalize_domain(std::string_view input) {
    const auto first = input.find_first_not_of(" \t\r\n");
    if (first == std::string_view::npos) return std::nullopt;
    input = input.substr(first, input.find_last_not_of(" \t\r\n") - first + 1);
    if (input.size() > 1024) return std::nullopt;

    auto name = to_ascii(input);
    if (!name) return std::nullopt;
    if (name->ends_with('.')) name->pop_back();
    if (name->empty() || name->size() > 253) return std::nullopt;

    std::size_t length = 0;
    bool numeric = true;  // whether the current label is all digits
    char previous = '.';
    for (char& c : *name) {
        if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
        if (c == '.') {
            if (length == 0 || previous == '-') return std::nullopt;
            length = 0;
            numeric = true;
        } else {
            const bool digit = c >= '0' && c <= '9';
            if (!digit && !(c >= 'a' && c <= 'z') && c != '-' && c != '_') return std::nullopt;
            if (length == 0 && c == '-') return std::nullopt;
            if (++length > 63) return std::nullopt;
            numeric = numeric && digit;
        }
        previous = c;
    }
    if (length == 0 || previous == '-' || numeric) return std::nullopt;
    return name;
}
}
