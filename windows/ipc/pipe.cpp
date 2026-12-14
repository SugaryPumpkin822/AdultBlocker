#include "ipc/pipe.hpp"
#include <windows.h>
#include <sddl.h>
#include <stdexcept>

namespace pb::ipc {
namespace {
constexpr wchar_t kPipe[] = L"\\\\.\\pipe\\PornBlock";
constexpr DWORD kLimit = 65536;

/// Finishes an overlapped operation within the timeout, cancelling it otherwise.
bool finish(HANDLE pipe, BOOL started, OVERLAPPED& io, DWORD& bytes, DWORD timeout) {
    if (!started && GetLastError() != ERROR_IO_PENDING) return false;
    if (WaitForSingleObject(io.hEvent, timeout) != WAIT_OBJECT_0) CancelIoEx(pipe, &io);
    return GetOverlappedResult(pipe, &io, &bytes, TRUE) != 0;
}
}

std::optional<std::string> request(const std::string& message) {
    // Ask only for the rights the pipe grants: GENERIC_WRITE would include "create pipe instance" and be denied.
    HANDLE pipe = INVALID_HANDLE_VALUE;
    for (int attempt = 0; attempt < 2 && pipe == INVALID_HANDLE_VALUE; ++attempt) {
        pipe = CreateFileW(kPipe, GENERIC_READ | FILE_WRITE_DATA | FILE_WRITE_ATTRIBUTES, 0, nullptr, OPEN_EXISTING,
                           SECURITY_SQOS_PRESENT | SECURITY_IDENTIFICATION, nullptr);
        if (pipe == INVALID_HANDLE_VALUE && (GetLastError() != ERROR_PIPE_BUSY || !WaitNamedPipeW(kPipe, 2000))) break;
    }
    if (pipe == INVALID_HANDLE_VALUE) return std::nullopt;
    std::string reply(kLimit, '\0');
    DWORD mode = PIPE_READMODE_MESSAGE, read = 0;
    const bool ok = SetNamedPipeHandleState(pipe, &mode, nullptr, nullptr) &&
        TransactNamedPipe(pipe, const_cast<char*>(message.data()), static_cast<DWORD>(message.size()),
                          reply.data(), kLimit, &read, nullptr);
    CloseHandle(pipe);
    if (!ok) return std::nullopt;
    reply.resize(read);
    return reply;
}

PipeServer::PipeServer(Handler handler, std::shared_ptr<spdlog::logger> log) {
    // Interactive users may read and write, but not create instances of this pipe.
    PSECURITY_DESCRIPTOR descriptor = nullptr;
    if (!ConvertStringSecurityDescriptorToSecurityDescriptorW(L"D:(A;;GA;;;SY)(A;;GA;;;BA)(A;;GA;;;LS)(A;;0x12019b;;;IU)",
                                                              SDDL_REVISION_1, &descriptor, nullptr))
        throw std::runtime_error("cannot build pipe security");
    SECURITY_ATTRIBUTES security{sizeof(SECURITY_ATTRIBUTES), descriptor, FALSE};
    pipe_ = CreateNamedPipeW(kPipe, PIPE_ACCESS_DUPLEX | FILE_FLAG_OVERLAPPED | FILE_FLAG_FIRST_PIPE_INSTANCE,
                             PIPE_TYPE_MESSAGE | PIPE_READMODE_MESSAGE | PIPE_REJECT_REMOTE_CLIENTS, 1, kLimit, 8192, 0, &security);
    LocalFree(descriptor);
    if (pipe_ == INVALID_HANDLE_VALUE) throw std::runtime_error("cannot create pipe, error " + std::to_string(GetLastError()));

    thread_ = std::jthread([this, handler = std::move(handler), log = std::move(log)](std::stop_token stop) {
        const HANDLE event = CreateEventW(nullptr, TRUE, FALSE, nullptr);
        while (event && !stop.stop_requested()) {
            OVERLAPPED io{};
            io.hEvent = event;
            DWORD bytes = 0;
            bool connected = ConnectNamedPipe(pipe_, &io) != 0;
            if (!connected) {
                const DWORD error = GetLastError();
                connected = error == ERROR_PIPE_CONNECTED;
                if (error == ERROR_IO_PENDING) {
                    while (WaitForSingleObject(event, 500) == WAIT_TIMEOUT && !stop.stop_requested()) {}
                    if (stop.stop_requested()) CancelIoEx(pipe_, &io);
                    connected = GetOverlappedResult(pipe_, &io, &bytes, TRUE) != 0;
                }
            }
            if (connected) {
                try {
                    char buffer[8192];
                    ResetEvent(event);
                    if (finish(pipe_, ReadFile(pipe_, buffer, sizeof buffer, nullptr, &io), io, bytes, 3000)) {
                        const auto reply = handler(std::string(buffer, bytes));
                        ResetEvent(event);
                        if (finish(pipe_, WriteFile(pipe_, reply.data(), static_cast<DWORD>(reply.size()), nullptr, &io), io, bytes, 3000)) {
                            // Wait for the client to close, so the reply is not discarded by the disconnect.
                            ResetEvent(event);
                            finish(pipe_, ReadFile(pipe_, buffer, sizeof buffer, nullptr, &io), io, bytes, 1000);
                        }
                    }
                } catch (const std::exception& e) {
                    log->error("IPC request failed: {}", e.what());
                }
            }
            DisconnectNamedPipe(pipe_);
            ResetEvent(event);
        }
        if (event) CloseHandle(event);
    });
}

PipeServer::~PipeServer() {
    thread_.request_stop();
    if (thread_.joinable()) thread_.join();
    CloseHandle(pipe_);
}
}
