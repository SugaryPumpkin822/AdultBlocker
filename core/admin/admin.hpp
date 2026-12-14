#pragma once
#include "filtering/filter.hpp"
#include <functional>
#include <memory>
#include <optional>

namespace pb {
std::filesystem::path default_data_dir();
/// Path of the classifier model installed beside the running program.
std::filesystem::path model_path(const std::filesystem::path& program);

/// Records a user report. Returns "received" or "duplicate"; throws std::invalid_argument on bad input.
std::string submit_report(Database&, const std::string& domain, const std::string& category, const std::string& comment);
/// action: approve | reject | duplicate. Approval adds a block rule unless an allow rule conflicts.
void review_report(Database&, std::int64_t id, const std::string& action);

/// Handles one unprivileged IPC request (status, check, report). Always returns a JSON reply.
std::string handle_request(const std::string& request, Database&, FilterEngine&);

/// Administrative commands shared by the CLI and dashboard.
class Admin {
public:
    using Scorer = std::function<float(const std::string&)>;
    explicit Admin(std::filesystem::path data, Scorer scorer = {});
    std::string run(const std::vector<std::string>& args);

private:
    FilterEngine& engine();
    std::filesystem::path data_;
    Scorer scorer_;
    std::optional<Database> db_;
    std::unique_ptr<FilterEngine> engine_;
};
}
