#include "admin/admin.hpp"
#include "filtering/domain.hpp"
#include <nlohmann/json.hpp>
#include <algorithm>
#include <chrono>
#include <deque>
#include <map>
#include <fstream>
#include <sstream>
#ifdef _WIN32
#include "ipc/pipe.hpp"
#include <windows.h>
#include <shlobj.h>
#include <psapi.h>
#endif

namespace pb {
namespace fs = std::filesystem;
using nlohmann::json;

fs::path default_data_dir() {
#ifdef _WIN32
    PWSTR path = nullptr;
    if (FAILED(SHGetKnownFolderPath(FOLDERID_ProgramData, 0, nullptr, &path))) throw std::runtime_error("no ProgramData folder");
    const fs::path result = fs::path(path) / "PornBlock";
    CoTaskMemFree(path);
    return result;
#else
    return "pornblock-data";
#endif
}

fs::path model_path(const fs::path& program) {
#ifdef _WIN32
    static_cast<void>(program);
    wchar_t self[MAX_PATH]{};
    GetModuleFileNameW(nullptr, self, MAX_PATH);
    return fs::path(self).parent_path() / "domain_classifier.onnx";
#else
    return fs::absolute(program).parent_path() / "domain_classifier.onnx";
#endif
}

std::string submit_report(Database& db, const std::string& input, const std::string& category, const std::string& comment) {
    static const std::vector<std::string> categories{"adult_content", "explicit_imagery", "adult_services",
                                                     "suspicious_redirect", "incorrect_classification", "other"};
    const auto domain = normalize_domain(input);
    if (!domain || domain->find('.') == std::string::npos) throw std::invalid_argument("invalid domain");
    if (std::ranges::find(categories, category) == categories.end()) throw std::invalid_argument("invalid category");
    if (comment.size() > 1000) throw std::invalid_argument("comment too long");
    std::string result = "received";
    db.transaction([&] {
        if (!db.query("SELECT 1 FROM website_reports WHERE domain=? AND category=? AND status IN('PENDING','UNDER_REVIEW')",
                      {*domain, category}).empty()) { result = "duplicate"; return; }
        const auto open = db.query("SELECT count(*) FROM website_reports WHERE status='PENDING'");
        if (std::get<std::int64_t>(open[0][0]) >= 1000) throw std::invalid_argument("too many reports are waiting for review");
        db.query("INSERT INTO website_reports(domain,category,comment) VALUES(?,?,?)", {*domain, category, comment});
    });
    return result;
}

void review_report(Database& db, std::int64_t id, const std::string& action) {
    const std::string status = action == "approve" ? "APPROVED" : action == "reject" ? "REJECTED" : action == "duplicate" ? "DUPLICATE" : "";
    if (status.empty()) throw std::invalid_argument("action must be approve, reject or duplicate");
    db.transaction([&] {
        const auto rows = db.query("SELECT domain FROM website_reports WHERE id=? AND status IN('PENDING','UNDER_REVIEW')", {id});
        if (rows.empty()) throw std::invalid_argument("no open report with that id");
        const auto domain = std::get<std::string>(rows[0][0]);
        if (action == "approve") {
            for (std::size_t at = 0; at != std::string::npos; at = domain.find('.', at), at = at == std::string::npos ? at : at + 1)
                if (!db.query("SELECT 1 FROM domain_rules WHERE list='allow' AND domain=?", {domain.substr(at)}).empty())
                    throw std::invalid_argument("allowlist conflict: " + domain.substr(at) + " is allowed; remove that rule first");
            db.query("INSERT OR IGNORE INTO domain_rules(domain,list,category,source) VALUES(?,'block','adult','report')", {domain});
        }
        db.query("UPDATE website_reports SET status=?, decision=?, reviewed_at=unixepoch() WHERE id=?", {status, action, id});
        db.query("INSERT INTO logs(kind,message) VALUES('audit',?)", {action + " report for " + domain});
    });
}

std::string handle_request(const std::string& text, Database& db, FilterEngine& engine) {
    json reply{{"ok", false}, {"version", "0.1.0"}};
    try {
        if (text.size() > 4096) throw std::invalid_argument("request too large");
        const auto request = json::parse(text);
        const auto id = request.value("id", std::string());
        if (id.size() > 64) throw std::invalid_argument("id too long");
        reply["id"] = id;
        const auto type = request.at("type").get<std::string>();
        if (type == "status") {
            reply["protection"] = engine.config().protection_enabled;
            const auto s = engine.stats();
            reply["lookups"] = s.lookups;
            reply["blocked"] = s.blocked;
            reply["cache_hits"] = s.cache_hits;
            reply["classified"] = s.classified;
            reply["classify_us"] = s.classify_us;
#ifdef _WIN32
            PROCESS_MEMORY_COUNTERS memory{};
            if (K32GetProcessMemoryInfo(GetCurrentProcess(), &memory, sizeof memory))
                reply["memory_mb"] = static_cast<double>(memory.WorkingSetSize) / 1048576.0;
            FILETIME created, exited, kernel, user;
            if (GetProcessTimes(GetCurrentProcess(), &created, &exited, &kernel, &user)) {
                const auto ticks = [](FILETIME t) { return (static_cast<std::uint64_t>(t.dwHighDateTime) << 32) | t.dwLowDateTime; };
                reply["cpu_seconds"] = static_cast<double>(ticks(kernel) + ticks(user)) / 1e7;
            }
#endif
        } else if (type == "check") {
            const auto verdict = engine.evaluate(request.at("domain").get<std::string>());
            static constexpr const char* names[] = {"ALLOW", "BLOCK", "UNKNOWN", "REVIEW"};
            reply["decision"] = names[static_cast<int>(verdict.decision)];
        } else if (type == "report") {
            reply["result"] = submit_report(db, request.at("domain").get<std::string>(),
                                            request.at("category").get<std::string>(), request.value("comment", std::string()));
        } else {
            throw std::invalid_argument("unknown request type");
        }
        reply["ok"] = true;
    } catch (const std::exception& e) {
        reply["error"] = e.what();
    }
    return reply.dump(-1, ' ', false, json::error_handler_t::replace);
}

Admin::Admin(fs::path data, Scorer scorer) : data_(std::move(data)), scorer_(std::move(scorer)) {}

FilterEngine& Admin::engine() {
    if (!db_) {
        fs::create_directories(data_);
        db_.emplace(data_ / "pornblock.db");
    }
    if (!engine_) {
        engine_ = std::make_unique<FilterEngine>(*db_, load_config(data_ / "config.json"));
        if (scorer_) engine_->set_classifier(scorer_);
    }
    engine_->set_config(load_config(data_ / "config.json"));
    return *engine_;
}

std::string Admin::run(const std::vector<std::string>& args) {
    const auto arg = [&](std::size_t i) -> std::string {
        if (i >= args.size() || args[i].empty()) throw std::invalid_argument("missing argument (try: help)");
        return args[i];
    };
    const auto command = args.empty() ? std::string("help") : args[0];
    std::ostringstream out;
    if (command == "diagnose") {
        std::ifstream in(data_ / "logs" / "pornblock.log");
        std::map<std::string, int> seen;
        for (std::string line; std::getline(in, line);)
            for (const char* tag : {"] BLOCK ", "] REVIEW "})
                if (const auto at = line.find(tag); at != std::string::npos) ++seen[line.substr(at + 2)];
        if (seen.empty()) return "Nothing blocked or flagged in the current log.\n";
        for (const auto& [entry, count] : seen) out << count << "x  " << entry << '\n';
        out << "If a game or app broke, allow the blocked name: allowlist add NAME\n";
    } else if (command == "gamecheck") {
        // A policy check only: it does not connect to anything or prove that a game works.
        for (const char* host : {"store.steampowered.com", "api.steampowered.com", "steamcommunity.com", "steamcdn-a.akamaihd.net",
                                 "store.epicgames.com", "launcher-public-service-prod06.ol.epicgames.com", "connect.ubisoft.com",
                                 "public-ubiservices.ubi.com", "discord.com", "gateway.discord.gg"}) {
            const auto v = engine().evaluate(host);
            out << (v.decision == Decision::Block ? "BLOCKED  " : v.decision == Decision::Review ? "flagged  " : "ok       ") << host << '\n';
        }
    } else if (command == "set") {
        const auto file = data_ / "config.json";
        fs::create_directories(data_);
        auto config = load_config(file);
        const auto key = arg(1), value = arg(2);
        if (key == "offline" && (value == "on" || value == "off")) config.offline_mode = value == "on";
        else if (key == "gpu" && (value == "on" || value == "off")) config.use_gpu = value == "on";
        else if (key == "diagnostics" && (value == "on" || value == "off")) config.log_allowed = value == "on";
        else if (key == "cache") config.cache_entries = std::stoi(value);
        else if (key == "unknown") config.unknown_domain_action = value;
        else if (key == "upstream") config.upstream_dns = value;
        else if (key == "gpu_memory") config.gpu_memory_mb = std::stoi(value);
        else if (key == "timeout") config.inference_timeout_ms = std::stoi(value);
        else throw std::invalid_argument("set offline|gpu|diagnostics on|off, or cache|unknown|upstream|gpu_memory|timeout VALUE");
        save_config(config, file);
        engine();
        db_->query("INSERT INTO config_history(config_json) VALUES(?)", {key + "=" + value});
        out << "Saved. Upstream and GPU changes need a service restart.\n";
#ifdef _WIN32
    } else if (command == "startup") {
        const auto verb = arg(1);
        if (verb != "on" && verb != "off") throw std::invalid_argument("startup on|off");
        const SC_HANDLE manager = OpenSCManagerW(nullptr, nullptr, SC_MANAGER_CONNECT);
        const SC_HANDLE service = manager ? OpenServiceW(manager, L"PornBlock", SERVICE_CHANGE_CONFIG) : nullptr;
        const bool ok = service && ChangeServiceConfigW(service, SERVICE_NO_CHANGE, verb == "on" ? SERVICE_AUTO_START : SERVICE_DEMAND_START,
            SERVICE_NO_CHANGE, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr);
        if (service) CloseServiceHandle(service);
        if (manager) CloseServiceHandle(manager);
        if (!ok) throw std::runtime_error("cannot change the service startup type (run as administrator)");
        out << "Start with Windows: " << verb << '\n';
#endif
    } else if (command == "ai" && args.size() > 1 && args[1] == "benchmark") {
        if (!scorer_) throw std::runtime_error("this build has no classifier");
        const auto time = [&](int count) {
            const auto start = std::chrono::steady_clock::now();
            for (int i = 0; i < count; ++i) scorer_("host" + std::to_string(i) + ".example.com");
            return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
        };
        out << "First call including model load: " << time(1) << " ms\nAverage of 1000: " << time(1000) / 1000 << " ms\n";
    } else if (command == "help") {
        return "diagnose | gamecheck | ai benchmark | startup on|off\nset offline|gpu|diagnostics on|off\nset cache|unknown|upstream|gpu_memory|timeout VALUE\n"
               "status | enable | disable | check DOMAIN | logs [N] | config show\n"
               "blocklist list|add D|remove D|import FILE\nallowlist list|add D|remove D\n"
               "reports list|approve N|reject N|duplicate N\nai status|on|off|block|review|threshold X\n";
    }
    if (!out.str().empty()) return out.str();
    if (command == "status") {
#ifdef _WIN32
        const auto reply = ipc::request(R"({"type":"status"})");
        if (reply) {
            const auto s = json::parse(*reply);
            out << "Service: running\nProtection: " << (s.value("protection", false) ? "on" : "OFF")
                << "\nSince start: " << s.value("lookups", 0) << " lookups, " << s.value("blocked", 0)
                << " blocked, " << s.value("cache_hits", 0) << " cache hits\nClassifier: " << s.value("classified", 0)
                << " names, average " << s.value("classify_us", 0.0) << " us\nService memory: " << s.value("memory_mb", 0.0)
                << " MB, CPU time " << s.value("cpu_seconds", 0.0) << " s\n";
        } else {
            out << "Service: not reachable\n";
        }
#endif
        engine();
        for (const auto* list : {"block", "allow"})
            out << list << " rules: " << std::get<std::int64_t>(db_->query("SELECT count(*) FROM domain_rules WHERE list=?", {std::string(list)})[0][0]) << '\n';
        out << "Reports waiting: " << std::get<std::int64_t>(db_->query("SELECT count(*) FROM website_reports WHERE status='PENDING'")[0][0]) << '\n';
    } else if (command == "logs") {
        std::ifstream in(data_ / "logs" / "pornblock.log");
        if (!in) return "No log yet (or run as administrator).\n";
        const auto limit = args.size() > 1 ? std::stoul(args[1]) : 40;
        std::deque<std::string> lines;
        for (std::string line; std::getline(in, line);) {
            lines.push_back(line);
            if (lines.size() > limit) lines.pop_front();
        }
        for (const auto& line : lines) out << line << '\n';
    } else if (command == "check") {
        const auto v = engine().evaluate(arg(1));
        static constexpr const char* decisions[] = {"ALLOW", "BLOCK", "UNKNOWN", "REVIEW"};
        static constexpr const char* reasons[] = {"protection off", "invalid name", "allow rule", "block rule", "no rule", "classifier"};
        out << decisions[static_cast<int>(v.decision)] << " (" << reasons[static_cast<int>(v.reason)] << ") " << v.matched << '\n';
    } else if (command == "blocklist" || command == "allowlist") {
        auto& e = engine();
        const auto list = command == "blocklist" ? RuleList::Block : RuleList::Allow;
        const auto verb = arg(1);
        if (verb == "list") {
            // Imported lists can hold millions of rows, so only hand-made and report rules are shown.
            for (const auto& row : db_->query("SELECT domain FROM domain_rules WHERE list=? AND source<>'import' ORDER BY domain LIMIT 500",
                                              {std::string(list == RuleList::Block ? "block" : "allow")}))
                out << std::get<std::string>(row[0]) << '\n';
        } else if (verb == "add") {
            if (!e.add_rule(list, arg(2))) throw std::invalid_argument("invalid domain");
            out << "Added.\n";
        } else if (verb == "remove") {
            out << (e.remove_rule(list, arg(2)) ? "Removed.\n" : "No such rule.\n");
        } else if (verb == "import" && list == RuleList::Block) {
            const auto r = e.import_blocklist(arg(2), "adult");
            out << "added " << r.added << ", skipped " << r.skipped << '\n';
        } else {
            throw std::invalid_argument("unknown list command");
        }
    } else if (command == "reports") {
        engine();
        if (arg(1) == "list") {
            for (const auto& r : db_->query("SELECT id, status, domain, category, datetime(submitted_at,'unixepoch'), coalesce(comment,'') "
                                            "FROM website_reports ORDER BY status<>'PENDING', id DESC LIMIT 200")) {
                out << std::get<std::int64_t>(r[0]);
                for (std::size_t i = 1; i < r.size(); ++i) out << "  " << std::get<std::string>(r[i]);
                out << '\n';
            }
        } else {
            review_report(*db_, std::stoll(arg(2)), arg(1));
            out << "Done.\n";
        }
    } else if (command == "enable" || command == "disable" || command == "ai" || command == "config") {
        fs::create_directories(data_);
        const auto file = data_ / "config.json";
        auto config = load_config(file);
        const auto verb = command == "ai" || command == "config" ? arg(1) : command;
        if (verb == "enable") config.protection_enabled = true;
        else if (verb == "disable") config.protection_enabled = false;
        else if (command == "ai" && (verb == "on" || verb == "off")) config.ai_enabled = verb == "on";
        else if (command == "ai" && (verb == "block" || verb == "review")) config.ai_action = verb;
        else if (command == "ai" && verb == "threshold") config.ai_threshold = std::stod(arg(2));
        else if (!(command == "ai" && verb == "status") && !(command == "config" && verb == "show"))
            throw std::invalid_argument("unknown command");
        if (verb != "status" && verb != "show") save_config(config, file);
        out << "Protection: " << (config.protection_enabled ? "on" : "off") << "\nClassifier: " << (config.ai_enabled ? "on" : "off")
            << ", action " << config.ai_action << ", threshold " << config.ai_threshold << " (CPU)\nUpstream DNS: " << config.upstream_dns
            << "\nUnknown domains: " << config.unknown_domain_action << '\n';
    } else {
        throw std::invalid_argument("unknown command (try: help)");
    }
    return out.str();
}
}
