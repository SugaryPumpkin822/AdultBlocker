#include "configuration/config.hpp"
#include "dns/server.hpp"
#include "logging/log.hpp"
#include "admin/admin.hpp"
#ifdef _WIN32
#include "ipc/pipe.hpp"
#include "wfp/wfp.hpp"
#endif
#ifdef PORNBLOCK_AI
#include "inference/classifier.hpp"
#endif
#include <atomic>
#include <chrono>
#include <csignal>
#include <iostream>
#ifdef _WIN32
#include <windows.h>
#include <sddl.h>
#include <aclapi.h>
#include <shlobj.h>
#endif

namespace fs = std::filesystem;
using namespace pb;

namespace {
std::atomic<bool> stopping{false};


/// Runs the DNS proxy until `stopping` is set. ready() is called once both listeners are bound.
void run_proxy(const fs::path& data, const fs::path& model, std::uint16_t port, void (*ready)()) {
    const auto config = load_config(data / "config.json");
    auto log = make_logger(data / "logs" / "pornblock.log", spdlog::level::info);
    try {
        Database db(data / "pornblock.db");
        FilterEngine engine(db, config);
#ifdef PORNBLOCK_AI
        std::optional<ai::Classifier> classifier;
        {
            try {
                classifier.emplace(model, ai::Options{config.use_gpu, config.gpu_memory_mb, config.inference_timeout_ms});
                if (config.use_gpu && !classifier->on_gpu()) log->warn("GPU not available in this build or PC, using CPU");
                engine.set_classifier([&](const std::string& d) { return classifier->score(d); });
                log->info("classifier loaded");
            } catch (const std::exception& e) {  // list filtering must keep working without the model
                log->error("classifier unavailable: {}", e.what());
            }
        }
#else
        static_cast<void>(model);
#endif
        const auto forward = dns::make_forwarder(config.upstream_dns);
        dns::Server v4("127.0.0.1", port, engine, forward, log);
        std::unique_ptr<dns::Server> v6;  // optional: some machines have IPv6 disabled
        try {
            v6 = std::make_unique<dns::Server>("::1", port, engine, forward, log);
        } catch (const std::exception& e) {
            log->warn("IPv6 listener unavailable: {}", e.what());
        }
        log->info("listening on 127.0.0.1{} port {}", v6 ? " and ::1" : "", port);
        log->flush();
#ifdef _WIN32
        ipc::PipeServer pipe([&](const std::string& request) { return handle_request(request, db, engine); }, log);
#endif
        ready();
        const auto config_file = data / "config.json";
        auto stamp = [&] { std::error_code e; const auto t = fs::last_write_time(config_file, e); return e ? fs::file_time_type{} : t; };
        auto seen = stamp();
        while (!stopping) {
            std::this_thread::sleep_for(std::chrono::milliseconds(500));
            if (const auto now = stamp(); now != seen) {
                seen = now;
                try { engine.set_config(load_config(config_file)); log->info("configuration reloaded"); }
                catch (const std::exception& e) { log->error("configuration not reloaded: {}", e.what()); }
            }
            log->flush();
        }
        log->info("stopped");
    } catch (const std::exception& e) {
        log->critical("{}", e.what());
        throw;
    }
}

#ifdef _WIN32
constexpr wchar_t kName[] = L"PornBlock";
SERVICE_STATUS_HANDLE status_handle = nullptr;

void report(DWORD state, DWORD error = NO_ERROR) {
    SERVICE_STATUS s{SERVICE_WIN32_OWN_PROCESS, state, 0, error, 0, 0, 10000};
    if (state == SERVICE_RUNNING) s.dwControlsAccepted = SERVICE_ACCEPT_STOP | SERVICE_ACCEPT_SHUTDOWN;
    SetServiceStatus(status_handle, &s);
}
DWORD WINAPI control(DWORD code, DWORD, void*, void*) {
    if (code == SERVICE_CONTROL_STOP || code == SERVICE_CONTROL_SHUTDOWN) { report(SERVICE_STOP_PENDING); stopping = true; return NO_ERROR; }
    return code == SERVICE_CONTROL_INTERROGATE ? NO_ERROR : ERROR_CALL_NOT_IMPLEMENTED;
}
void WINAPI service_main(DWORD, LPWSTR*) {
    status_handle = RegisterServiceCtrlHandlerExW(kName, control, nullptr);
    if (!status_handle) return;
    report(SERVICE_START_PENDING);
    try {
        run_proxy(default_data_dir(), model_path(""), 53, [] { report(SERVICE_RUNNING); });
        report(SERVICE_STOPPED);
    } catch (const std::exception&) {  // already logged by run_proxy when logging is available
        // Exit without reporting STOPPED so the recovery actions restart the service.
        ExitProcess(1);
    }
}

void check(BOOL ok, const char* what) {
    if (!ok) throw std::runtime_error(std::string(what) + " failed, Windows error " + std::to_string(GetLastError()));
}
using ServiceHandle = std::unique_ptr<std::remove_pointer_t<SC_HANDLE>, decltype(&CloseServiceHandle)>;
ServiceHandle wrap(SC_HANDLE h, const char* what) { check(h != nullptr, what); return {h, &CloseServiceHandle}; }

/// Only SYSTEM, Administrators and the service account may touch rules, config and logs.
void protect(const fs::path& dir) {
    fs::create_directories(dir);
    PSECURITY_DESCRIPTOR descriptor = nullptr;
    check(ConvertStringSecurityDescriptorToSecurityDescriptorW(L"D:P(A;OICI;FA;;;SY)(A;OICI;FA;;;BA)(A;OICI;FA;;;LS)",
                                                              SDDL_REVISION_1, &descriptor, nullptr), "build ACL");
    BOOL present = FALSE, defaulted = FALSE;
    PACL acl = nullptr;
    GetSecurityDescriptorDacl(descriptor, &present, &acl, &defaulted);
    auto name = dir.wstring();
    const DWORD result = SetNamedSecurityInfoW(name.data(), SE_FILE_OBJECT,
        DACL_SECURITY_INFORMATION | PROTECTED_DACL_SECURITY_INFORMATION, nullptr, nullptr, acl, nullptr);
    LocalFree(descriptor);
    if (result != ERROR_SUCCESS) throw std::runtime_error("cannot protect data folder, error " + std::to_string(result));
}

void install() {
    wchar_t self[MAX_PATH];
    check(GetModuleFileNameW(nullptr, self, MAX_PATH) < MAX_PATH, "locate executable");
    PWSTR programs = nullptr;
    check(SUCCEEDED(SHGetKnownFolderPath(FOLDERID_ProgramFiles, 0, nullptr, &programs)), "find Program Files");
    const auto target = fs::path(programs) / "PornBlock" / "pornblockd.exe";
    CoTaskMemFree(programs);
    // Program Files is admin-writable only, and the service account can read it.
    fs::create_directories(target.parent_path());
    if (!fs::exists(target) || !fs::equivalent(self, target)) fs::copy_file(self, target, fs::copy_options::overwrite_existing);
#ifdef PORNBLOCK_AI
    for (const auto* file : {L"onnxruntime.dll", L"domain_classifier.onnx"}) {
        const auto source = fs::path(self).parent_path() / file;
        const auto destination = target.parent_path() / file;
        if (!fs::exists(destination) || !fs::equivalent(source, destination))
            fs::copy_file(source, destination, fs::copy_options::overwrite_existing);
    }
#endif
    protect(default_data_dir());

    const auto manager = wrap(OpenSCManagerW(nullptr, nullptr, SC_MANAGER_CREATE_SERVICE), "open service manager (run as administrator)");
    const auto command = L"\"" + target.wstring() + L"\" service";
    if (const SC_HANDLE existing = OpenServiceW(manager.get(), kName, SERVICE_START)) {
        const ServiceHandle service{existing, &CloseServiceHandle};
        check(StartServiceW(service.get(), 0, nullptr) || GetLastError() == ERROR_SERVICE_ALREADY_RUNNING, "start service");
        return;
    }
    const auto service = wrap(CreateServiceW(manager.get(), kName, kName, SERVICE_ALL_ACCESS, SERVICE_WIN32_OWN_PROCESS,
        SERVICE_AUTO_START, SERVICE_ERROR_NORMAL, command.c_str(), nullptr, nullptr, nullptr, L"NT AUTHORITY\\LocalService", nullptr),
        "create service");
    SC_ACTION actions[3] = {{SC_ACTION_RESTART, 5000}, {SC_ACTION_RESTART, 30000}, {SC_ACTION_RESTART, 60000}};
    SERVICE_FAILURE_ACTIONSW failure{86400, nullptr, nullptr, 3, actions};
    check(ChangeServiceConfig2W(service.get(), SERVICE_CONFIG_FAILURE_ACTIONS, &failure), "set recovery");
    check(StartServiceW(service.get(), 0, nullptr), "start service");
}

void uninstall() {
    if (fs::exists(default_data_dir() / "dns-backup.json"))
        throw std::runtime_error("adapters still use PornBlock; run scripts\\dns.ps1 disable first");
    const auto manager = wrap(OpenSCManagerW(nullptr, nullptr, SC_MANAGER_CONNECT), "open service manager");
    const auto service = wrap(OpenServiceW(manager.get(), kName, SERVICE_STOP | DELETE), "open service (run as administrator)");
    SERVICE_STATUS s{};
    if (!ControlService(service.get(), SERVICE_CONTROL_STOP, &s)) check(GetLastError() == ERROR_SERVICE_NOT_ACTIVE, "stop service");
    check(DeleteService(service.get()), "delete service");
    wfp::disable();
}
#endif

int usage() {
    std::cerr << "pornblockd [--data DIR] console [PORT] | block DOMAIN | allow DOMAIN | import FILE\n"
                 "pornblockd install | uninstall | wfp on|off   (Windows, as administrator)\n";
    return 2;
}
}

int main(int argc, char** argv) {
    try {
        std::vector<std::string> args(argv + 1, argv + argc);
        fs::path data;
        if (args.size() >= 2 && args[0] == "--data") { data = args[1]; args.erase(args.begin(), args.begin() + 2); }
        if (args.empty()) return usage();
        const auto& command = args[0];
#ifdef _WIN32
        if (command == "service") {
            wchar_t name[] = L"PornBlock";
            SERVICE_TABLE_ENTRYW table[] = {{name, service_main}, {nullptr, nullptr}};
            check(StartServiceCtrlDispatcherW(table), "start service dispatcher");
            return 0;
        }
        if (command == "install") { install(); std::cout << "service installed and started\n"; return 0; }
        if (command == "wfp" && args.size() == 2 && (args[1] == "on" || args[1] == "off")) {
            if (args[1] == "on") {
                wchar_t self[MAX_PATH]{};
                GetModuleFileNameW(nullptr, self, MAX_PATH);
                wfp::enable(self);
            } else {
                wfp::disable();
            }
            std::cout << "outside DNS " << (args[1] == "on" ? "blocked\n" : "allowed\n");
            return 0;
        }
        if (command == "uninstall") { uninstall(); std::cout << "service removed\n"; return 0; }
#endif
        if (data.empty()) data = default_data_dir();
        fs::create_directories(data);
        if (command == "console") {
            const int port = args.size() > 1 ? std::stoi(args[1]) : 53;
            if (port < 1 || port > 65535) return usage();
            std::signal(SIGINT, [](int) { stopping = true; });
            std::signal(SIGTERM, [](int) { stopping = true; });
            run_proxy(data, model_path(argv[0]), static_cast<std::uint16_t>(port), [] { std::cout << "running, Ctrl+C to stop" << std::endl; });
            return 0;
        }
        if (args.size() != 2 || (command != "block" && command != "allow" && command != "import")) return usage();
        Database db(data / "pornblock.db");
        FilterEngine engine(db, load_config(data / "config.json"));
        if (command == "import") {
            const auto result = engine.import_blocklist(args[1], "adult");
            std::cout << "added " << result.added << ", skipped " << result.skipped << '\n';
        } else if (!engine.add_rule(command == "block" ? RuleList::Block : RuleList::Allow, args[1])) {
            std::cerr << "invalid domain\n";
            return 1;
        }
        return 0;
    } catch (const std::exception& e) {
        std::cerr << "error: " << e.what() << '\n';
        return 1;
    }
}
