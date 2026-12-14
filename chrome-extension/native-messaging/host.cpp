// Chrome Native Messaging host: relays a few validated request types to the service pipe.
#include "ipc/pipe.hpp"
#include <nlohmann/json.hpp>
#include <windows.h>
#include <shellapi.h>
#include <fcntl.h>
#include <io.h>
#include <cstdint>
#include <cstdio>
#include <filesystem>

using nlohmann::json;

namespace {
bool write_message(const std::string& text) {
    const auto size = static_cast<std::uint32_t>(text.size());
    return std::fwrite(&size, 4, 1, stdout) == 1 && std::fwrite(text.data(), 1, size, stdout) == size && std::fflush(stdout) == 0;
}
std::string answer(const std::string& text) {
    json reply{{"ok", false}};
    try {
        const auto request = json::parse(text);
        const auto type = request.at("type").get<std::string>();
        reply["id"] = request.value("id", std::string());
        if (type == "open_dashboard") {
            wchar_t self[MAX_PATH]{};
            GetModuleFileNameW(nullptr, self, MAX_PATH);
            const auto dashboard = std::filesystem::path(self).parent_path() / "PornBlockDashboard.exe";
            // Windows asks for administrator approval.
            const auto result = reinterpret_cast<INT_PTR>(ShellExecuteW(nullptr, L"open", dashboard.c_str(), nullptr, nullptr, SW_SHOWNORMAL));
            reply["ok"] = result > 32;
            if (result <= 32) reply["error"] = "The dashboard was not opened.";
        } else if (type == "status" || type == "check" || type == "report") {
            if (auto response = pb::ipc::request(text)) return *response;
            reply["error"] = "The PornBlock service is not running.";
        } else {
            reply["error"] = "unknown request type";
        }
    } catch (const std::exception& e) {
        reply["error"] = e.what();
    }
    return reply.dump(-1, ' ', false, json::error_handler_t::replace);
}
}

int main(int argc, char** argv) {
    // Chrome passes the calling extension's origin; the host manifest also restricts it.
    if (argc < 2 || std::string(argv[1]) != "chrome-extension://" PB_EXTENSION_ID "/") return 1;
    _setmode(_fileno(stdin), _O_BINARY);
    _setmode(_fileno(stdout), _O_BINARY);
    std::uint32_t size = 0;
    while (std::fread(&size, 4, 1, stdin) == 1) {
        if (size == 0 || size > 4096) return 1;
        std::string text(size, '\0');
        if (std::fread(text.data(), 1, size, stdin) != size || !write_message(answer(text))) return 1;
    }
    return 0;
}
